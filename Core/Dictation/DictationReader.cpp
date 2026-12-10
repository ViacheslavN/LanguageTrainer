#include "DictationReader.h"

#include "Core/Common/Text.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace LanguageTrainer
{
	namespace core
	{
		namespace dictation
		{
			const char* ToString(EPause pause)
			{
				switch (pause)
				{
				case EPause::Short: return "short";
				case EPause::Long: return "long";
				default: return "normal";
				}
			}

			bool ParsePause(const std::string& name, EPause& pause)
			{
				if (name == "short")
					pause = EPause::Short;
				else if (name == "normal")
					pause = EPause::Normal;
				else if (name == "long")
					pause = EPause::Long;
				else
					return false;
				return true;
			}

			void Validate(const SDictationOptions& options)
			{
				if (!(options.speed >= 0.5 && options.speed <= 2.0))
					throw CommonLib::CExcBase("Dictation: the speed {0} is not in 0.5..2", options.speed);
				if (!(options.dictationSpeed >= 0.5 && options.dictationSpeed <= 2.0))
					throw CommonLib::CExcBase("Dictation: the dictation speed {0} is not in 0.5..2", options.dictationSpeed);
				if (options.repeats < 1 || options.repeats > 5)
					throw CommonLib::CExcBase("Dictation: {0} repeats is not in 1..5", options.repeats);
				if (!(options.wordPause >= 0.0 && options.wordPause <= 5.0))
					throw CommonLib::CExcBase("Dictation: the pause after a word {0} s is not in 0..5", options.wordPause);
				if (options.partWords < 2 || options.partWords > 12)
					throw CommonLib::CExcBase("Dictation: parts of {0} words are not in 2..12", options.partWords);
			}

			// ---- the parts of a sentence ---------------------------------------------------

			namespace
			{
				std::vector<std::string> SplitWords(const std::string& text)
				{
					std::vector<std::string> words;
					size_t pos = 0;
					size_t start = std::string::npos;
					while (pos < text.size())
					{
						const size_t at = pos;
						const char32_t c = common::NextCodePoint(text, pos);
						if (common::IsPythonSpace(c))
						{
							if (start != std::string::npos)
								words.push_back(text.substr(start, at - start));
							start = std::string::npos;
						}
						else if (start == std::string::npos)
							start = at;
					}
					if (start != std::string::npos)
						words.push_back(text.substr(start));
					return words;
				}

				bool IsDash(const std::string& word)
				{
					return word == "-" || word == "\xE2\x80\x93" || word == "\xE2\x80\x94";   // - en dash, em dash
				}

				// A clause ends after this word.
				bool EndsClause(const std::string& word)
				{
					const char last = word.back();
					return last == ',' || last == ';' || last == ':' || IsDash(word);
				}

				std::string Join(const std::vector<std::string>& words, size_t from, size_t count)
				{
					std::string text;
					for (size_t i = from; i < from + count; ++i)
					{
						if (!text.empty())
							text += ' ';
						text += words[i];
					}
					return text;
				}
			}

			std::vector<std::string> SplitParts(const std::string& sentence, uint32_t maxWords)
			{
				maxWords = (std::max)(maxWords, 1u);
				const std::vector<std::string> words = SplitWords(sentence);

				// clauses, as [from, count) runs of words; a lone dash belongs to the clause before it
				std::vector<std::pair<size_t, size_t>> clauses;
				size_t from = 0;
				for (size_t i = 0; i < words.size(); ++i)
				{
					const bool dashNext = i + 1 < words.size() && IsDash(words[i + 1]);
					if (EndsClause(words[i]) && !dashNext)
					{
						clauses.emplace_back(from, i + 1 - from);
						from = i + 1;
					}
				}
				if (from < words.size())
					clauses.emplace_back(from, words.size() - from);

				// a one-word clause ("However,") joins the next one, the last one the one before
				for (size_t i = 0; i < clauses.size() && clauses.size() > 1;)
				{
					if (clauses[i].second > 1)
					{
						++i;
						continue;
					}
					if (i + 1 < clauses.size())
					{
						clauses[i + 1].first = clauses[i].first;
						clauses[i + 1].second += clauses[i].second;
						clauses.erase(clauses.begin() + ptrdiff_t(i));
					}
					else
					{
						clauses[i - 1].second += clauses[i].second;
						clauses.erase(clauses.begin() + ptrdiff_t(i));
					}
				}

				// long clauses in pieces of about equal length
				std::vector<std::string> parts;
				for (const std::pair<size_t, size_t>& clause : clauses)
				{
					const size_t count = clause.second;
					const size_t pieces = (count + maxWords - 1) / maxWords;
					size_t at = clause.first;
					for (size_t piece = 0; piece < pieces; ++piece)
					{
						const size_t size = count / pieces + (piece < count % pieces ? 1 : 0);
						parts.push_back(Join(words, at, size));
						at += size;
					}
				}
				return parts;
			}

			// ---- how a part is said --------------------------------------------------------

			namespace
			{
				// The spoken names of the marks in one language.
				struct SPunctuationNames
				{
					std::map<std::string, std::string> marks;   // "," -> "comma"
					std::string openQuote;
					std::string closeQuote;
					std::string dash;
					bool leftQuoteCloses = false;   // U+201C closes a quotation (Czech: „ ... “)
				};

				const SPunctuationNames* FindNames(const common::SLanguageProfile& language)
				{
					static const SPunctuationNames american = { {
						{ ",", "comma" }, { ".", "period" }, { "?", "question mark" }, { "!", "exclamation point" },
						{ ";", "semicolon" }, { ":", "colon" }, { "...", "ellipsis" },
						{ "(", "open parenthesis" }, { ")", "close parenthesis" },
						{ "[", "open square bracket" }, { "]", "close square bracket" } },
						"open quotes", "close quotes", "dash", false };
					static const SPunctuationNames british = { {
						{ ",", "comma" }, { ".", "full stop" }, { "?", "question mark" }, { "!", "exclamation mark" },
						{ ";", "semicolon" }, { ":", "colon" }, { "...", "ellipsis" },
						{ "(", "open bracket" }, { ")", "close bracket" },
						{ "[", "open square bracket" }, { "]", "close square bracket" } },
						"open quotes", "close quotes", "dash", false };
					static const SPunctuationNames czech = { {
						{ ",", "\xC4\x8D\xC3\xA1rka" }, { ".", "te\xC4\x8Dka" }, { "?", "otazn\xC3\xADk" }, { "!", "vyk\xC5\x99i\xC4\x8Dn\xC3\xADk" },
						{ ";", "st\xC5\x99" "edn\xC3\xADk" }, { ":", "dvojte\xC4\x8Dka" }, { "...", "t\xC5\x99i te\xC4\x8Dky" },
						{ "(", "z\xC3\xA1vorka" }, { ")", "konec z\xC3\xA1vorky" },
						{ "[", "hranat\xC3\xA1 z\xC3\xA1vorka" }, { "]", "konec hranat\xC3\xA9 z\xC3\xA1vorky" } },
						"uvozovky", "konec uvozovek", "poml\xC4\x8Dka", true };
					if (language.languageCode == "en")
						return language.id == "en-british" || language.espeakVoice == "en-gb" ? &british : &american;
					if (language.languageCode == "cs")
						return &czech;
					return nullptr;
				}

				bool StartsWith(const std::string& text, size_t at, const char* mark)
				{
					return text.compare(at, std::char_traits<char>::length(mark), mark) == 0;
				}

				bool EndsWith(const std::string& text, size_t end, const char* mark)
				{
					const size_t length = std::char_traits<char>::length(mark);
					return end >= length && text.compare(end - length, length, mark) == 0;
				}

				enum class EQuote { None, Open, Close, Straight, Left };

				// The mark at the start (or the end) of a word. 'key' is the mark's entry in
				// SPunctuationNames::marks, or empty for a quote.
				struct SMark
				{
					size_t length = 0;      // bytes; 0: no mark there
					std::string key;
					EQuote quote = EQuote::None;
				};

				SMark MarkAt(const std::string& word, size_t at, size_t end, bool leading)
				{
					struct SKnown { const char* text; const char* key; EQuote quote; bool leads; bool trails; };
					static const SKnown known[] = {
						{ "...", "...", EQuote::None, false, true },
						{ "\xE2\x80\xA6", "...", EQuote::None, false, true },              // the ellipsis character
						{ ",", ",", EQuote::None, false, true }, { ".", ".", EQuote::None, false, true },
						{ "?", "?", EQuote::None, false, true }, { "!", "!", EQuote::None, false, true },
						{ ";", ";", EQuote::None, false, true }, { ":", ":", EQuote::None, false, true },
						{ "(", "(", EQuote::None, true, false }, { ")", ")", EQuote::None, false, true },
						{ "[", "[", EQuote::None, true, false }, { "]", "]", EQuote::None, false, true },
						{ "\"", "", EQuote::Straight, true, true },
						{ "\xE2\x80\x9C", "", EQuote::Left, true, true },                   // left double quote
						{ "\xE2\x80\x9E", "", EQuote::Open, true, false },                  // low double quote
						{ "\xC2\xAB", "", EQuote::Open, true, false },                      // <<
						{ "\xE2\x80\x9D", "", EQuote::Close, false, true },                 // right double quote
						{ "\xC2\xBB", "", EQuote::Close, false, true },                     // >>
					};
					for (const SKnown& mark : known)
					{
						if (leading ? !mark.leads : !mark.trails)
							continue;
						const size_t length = std::char_traits<char>::length(mark.text);
						if (length > end - at)
							continue;
						if (leading ? StartsWith(word, at, mark.text) : EndsWith(word, end, mark.text))
						{
							SMark found;
							found.length = length;
							found.key = mark.key;
							found.quote = mark.quote;
							return found;
						}
					}
					return SMark();
				}

				// The spoken name of a mark; empty when the language has none for it.
				std::string NameOf(const SMark& mark, const SPunctuationNames& names, bool& quoteOpen)
				{
					switch (mark.quote)
					{
					case EQuote::None:
					{
						const auto found = names.marks.find(mark.key);
						return found != names.marks.end() ? found->second : std::string();
					}
					case EQuote::Open:
						quoteOpen = true;
						return names.openQuote;
					case EQuote::Close:
						quoteOpen = false;
						return names.closeQuote;
					case EQuote::Left:
						quoteOpen = !names.leftQuoteCloses;
						return names.leftQuoteCloses ? names.closeQuote : names.openQuote;
					default:   // a straight quote opens and closes in turn
						quoteOpen = !quoteOpen;
						return quoteOpen ? names.openQuote : names.closeQuote;
					}
				}
			}

			bool CanSpeakPunctuation(const common::SLanguageProfile& language)
			{
				return FindNames(language) != nullptr;
			}

			std::vector<SSpokenPiece> PlanPart(const std::string& part, const SDictationOptions& options,
				const common::SLanguageProfile& language, bool& quoteOpen)
			{
				const SPunctuationNames* names = options.speakPunctuation ? FindNames(language) : nullptr;
				const bool wordByWord = options.wordPause > 0.0;
				std::vector<SSpokenPiece> pieces;
				std::string run;   // the words read in one go
				auto flush = [&](const std::string& ending)
				{
					if (!run.empty())
						pieces.push_back({ run + ending, false });
					run.clear();
				};
				auto say = [&](const std::string& words)
				{
					if (words.empty())
						return;
					if (wordByWord)
						pieces.push_back({ words, false });
					else
						run += (run.empty() ? "" : " ") + words;
				};

				for (const std::string& word : SplitWords(part))
				{
					if (!names)
					{
						say(word);
						continue;
					}
					if (IsDash(word))
					{
						flush(std::string());
						pieces.push_back({ names->dash, true });
						continue;
					}
					// the marks before and after the word
					size_t from = 0;
					size_t to = word.size();
					std::vector<SMark> leading, trailing;
					for (SMark mark = MarkAt(word, from, to, true); mark.length > 0; mark = MarkAt(word, from, to, true))
					{
						leading.push_back(mark);
						from += mark.length;
					}
					for (SMark mark = MarkAt(word, from, to, false); mark.length > 0; mark = MarkAt(word, from, to, false))
					{
						trailing.insert(trailing.begin(), mark);
						to -= mark.length;
					}

					for (const SMark& mark : leading)
					{
						const std::string name = NameOf(mark, *names, quoteOpen);
						if (!name.empty())
						{
							flush(std::string());
							pieces.push_back({ name, true });
						}
					}
					say(word.substr(from, to - from));
					for (const SMark& mark : trailing)
					{
						const std::string name = NameOf(mark, *names, quoteOpen);
						if (name.empty())
							continue;
						// the voice still hears a comma or a full stop there (not its name): the melody stays right
						flush(mark.key.size() == 1 && std::string(",.?!;:").find(mark.key) != std::string::npos ? mark.key : std::string());
						pieces.push_back({ name, true });
					}
				}
				flush(std::string());
				return pieces;
			}

			// ---- the reader ----------------------------------------------------------------

			namespace
			{
				typedef std::chrono::steady_clock TClock;

				// One thing to say, and the silence after it.
				struct SItem
				{
					audio::SAudioClipPtr clip;
					double pauseSeconds = 0.0;
					uint32_t sentence = 0;
					uint32_t part = 0;
					uint32_t partCount = 0;
					uint32_t repeat = 0;
					uint32_t repeats = 0;
				};

				class CDictationReader final : public IDictationReader
				{
				public:
					CDictationReader(tts::ISpeechSynthesizerFactoryPtr synthesizerFactory, audio::IAudioPlayerPtr player, const SReaderConfig& config)
						: m_synthesizerFactory(std::move(synthesizerFactory))
						, m_player(std::move(player))
					{
						if (!m_synthesizerFactory || !m_player)
							throw CommonLib::CExcBase("Dictation: the synthesizer factory and the player are required");
						Check(config);
						m_config = config;
					}

					~CDictationReader() override
					{
						Stop();
					}

					void SetConfig(const SReaderConfig& config) override
					{
						Check(config);
						std::lock_guard<std::mutex> lock(m_mutex);
						m_config = config;
					}

					SReaderConfig GetConfig() const override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						return m_config;
					}

					bool Start(const std::string& text, EReadMode mode) override
					{
						std::lock_guard<std::mutex> control(m_controlMutex);
						StopLocked();
						std::vector<std::string> sentences = common::SplitSentences(text);
						if (sentences.empty())
							return false;
						SReaderConfig config;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							config = m_config;
							m_cancel.Reset();
							m_queue.clear();
							m_produced = false;
							m_status = SReaderStatus();
							m_status.state = EReaderState::Preparing;
							m_status.mode = mode;
							m_status.sentenceCount = uint32_t(sentences.size());
							m_status.revision = ++m_revision;
							m_running = true;
						}
						m_producer = std::thread([this, config, sentences, mode]() { Produce(config, sentences, mode); });
						m_speaker = std::thread([this]() { Speak(); });
						return true;
					}

					void Stop() override
					{
						std::lock_guard<std::mutex> control(m_controlMutex);
						StopLocked();
					}

					SReaderStatus GetStatus() const override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						return m_status;
					}

				private:
					enum { QueueLimit = 6 };   // how far the synthesis runs ahead

					static void Check(const SReaderConfig& config)
					{
						if (!config.language)
							throw CommonLib::CExcBase("Dictation: the language is required");
						Validate(config.options);
					}

					// m_controlMutex is held.
					void StopLocked()
					{
						bool running = false;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							running = m_running;
							m_cancel.Cancel();
						}
						m_wake.notify_all();
						if (running)
						{
							try
							{
								m_player->Stop();
							}
							catch (const std::exception&)
							{
							}
						}
						if (m_producer.joinable())
							m_producer.join();
						if (m_speaker.joinable())
							m_speaker.join();
						std::lock_guard<std::mutex> lock(m_mutex);
						m_running = false;
						m_queue.clear();
						if (m_status.state != EReaderState::Idle)
						{
							m_status.state = EReaderState::Idle;
							m_status.revision = ++m_revision;
						}
					}

					// Ends the reading with an error (either thread).
					void Fail(const std::string& error)
					{
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (m_cancel.IsCancelled())
								return;
							m_cancel.Cancel();
							m_running = false;
							m_status.error = error;
							m_status.state = EReaderState::Idle;
							m_status.revision = ++m_revision;
						}
						m_wake.notify_all();
					}

					// ---- the synthesis thread ----

					// Waits for room in the queue; false when cancelled.
					bool Push(const SItem& item)
					{
						std::unique_lock<std::mutex> lock(m_mutex);
						m_wake.wait(lock, [this]() { return m_cancel.IsCancelled() || m_queue.size() < size_t(QueueLimit); });
						if (m_cancel.IsCancelled())
							return false;
						m_queue.push_back(item);
						lock.unlock();
						m_wake.notify_all();
						return true;
					}

					void Produce(const SReaderConfig& config, const std::vector<std::string>& sentences, EReadMode mode)
					{
						try
						{
							const tts::ISpeechSynthesizerPtr synthesizer = m_synthesizerFactory->CreateSynthesizer(*config.language, nullptr);
							if (!synthesizer)
								throw CommonLib::CExcBase("The voice model is not installed");
							const SDictationOptions& options = config.options;
							tts::SSynthesisOptions whole;
							whole.voiceId = config.voice.empty() ? config.language->ttsVoice : config.voice;
							whole.speed = float(options.speed);
							tts::SSynthesisOptions slow = whole;
							slow.speed = float(options.dictationSpeed);

							// the time to write: a share of the part's own length, plus a little
							// (recorded dictations leave 4 to 7 s after two or three words said in about a second)
							const double factor = options.pause == EPause::Short ? 2.5 : options.pause == EPause::Long ? 6.0 : 4.0;
							const double extra = options.pause == EPause::Short ? 0.7 : options.pause == EPause::Long ? 1.5 : 1.0;

							bool quoteOpen = false;                                       // straight quotes open and close in turn
							std::map<std::string, audio::SAudioClipPtr> markClips;        // "comma" is synthesized once

							for (size_t s = 0; s < sentences.size(); ++s)
							{
								SItem item;
								item.sentence = uint32_t(s + 1);
								std::vector<std::string> parts;
								if (mode == EReadMode::Dictation)
									parts = SplitParts(sentences[s], options.partWords);

								if (mode == EReadMode::Listen || (options.sentenceFirst && parts.size() > 1))
								{
									item.clip = synthesizer->Synthesize(sentences[s], whole, &m_cancel);
									if (!item.clip)
										return;
									item.pauseSeconds = (mode == EReadMode::Listen ? 0.35 : 0.8) * config.pauseScale;
									item.partCount = uint32_t(parts.size());
									item.repeat = item.repeats = 1;
									if (!Push(item))
										return;
								}
								for (size_t p = 0; p < parts.size(); ++p)
								{
									// the part's pieces: words or runs of words, and the names of the marks
									const std::vector<SSpokenPiece> pieces = PlanPart(parts[p], options, *config.language, quoteOpen);
									std::vector<audio::SAudioClipPtr> clips;
									double seconds = 0.0;
									for (const SSpokenPiece& piece : pieces)
									{
										audio::SAudioClipPtr clip;
										const auto known = piece.punctuation ? markClips.find(piece.text) : markClips.end();
										if (known != markClips.end())
											clip = known->second;
										else
										{
											clip = synthesizer->Synthesize(piece.text, slow, &m_cancel);
											if (!clip)
												return;
											if (piece.punctuation)
												markClips[piece.text] = clip;
										}
										clips.push_back(clip);
										seconds += clip->DurationSeconds();
									}
									item.part = uint32_t(p + 1);
									item.partCount = uint32_t(parts.size());
									item.repeats = options.repeats;
									for (uint32_t repeat = 1; repeat <= options.repeats; ++repeat)
									{
										item.repeat = repeat;
										double owed = 0.0;   // the time to write words whose mark is still to be named
										for (size_t i = 0; i < pieces.size(); ++i)
										{
											item.clip = clips[i];
											const bool last = i + 1 == pieces.size();
											const bool markNext = !last && pieces[i + 1].punctuation;
											if (options.wordPause > 0.0)
											{
												// word by word: a mark follows its word closely, the time to write comes at the end
												if (last)
													item.pauseSeconds = seconds * factor + extra;
												else
													item.pauseSeconds = pieces[i + 1].punctuation ? 0.25 : options.wordPause;
											}
											else if (!pieces[i].punctuation)
											{
												// the time to write these words; when a mark follows, it is named at once
												// ("the park, full stop") and the one pause comes after it, not two pauses
												const double write = clips[i]->DurationSeconds() * factor + extra;
												if (markNext)
												{
													owed += write;
													item.pauseSeconds = 0.3;
												}
												else
													item.pauseSeconds = write;
											}
											else if (markNext || owed <= 0.0)
												item.pauseSeconds = 0.4;          // "open quotes" before its words, or another mark follows
											else
											{
												item.pauseSeconds = owed;         // "comma", "full stop": now the time to write
												owed = 0.0;
											}
											item.pauseSeconds *= config.pauseScale;
											if (!Push(item))
												return;
										}
									}
								}
							}
							{
								std::lock_guard<std::mutex> lock(m_mutex);
								m_produced = true;
							}
							m_wake.notify_all();
						}
						catch (const std::exception& exc)
						{
							Fail(exc.what());
						}
					}

					// ---- the playback thread ----

					void Speak()
					{
						try
						{
							for (;;)
							{
								SItem item;
								{
									std::unique_lock<std::mutex> lock(m_mutex);
									if (m_queue.empty() && !m_produced && !m_cancel.IsCancelled() && m_status.state != EReaderState::Preparing)
									{
										m_status.state = EReaderState::Preparing;   // the speech is not ready yet
										m_status.revision = ++m_revision;
									}
									m_wake.wait(lock, [this]() { return m_cancel.IsCancelled() || !m_queue.empty() || m_produced; });
									if (m_cancel.IsCancelled())
										return;
									if (m_queue.empty())
									{
										// the end of the text
										m_running = false;
										m_status.state = EReaderState::Idle;
										m_status.finished = true;
										m_status.revision = ++m_revision;
										return;
									}
									item = m_queue.front();
									m_queue.pop_front();
									m_status.state = EReaderState::Speaking;
									m_status.sentence = item.sentence;
									m_status.part = item.part;
									m_status.partCount = item.partCount;
									m_status.repeat = item.repeat;
									m_status.repeats = item.repeats;
									m_status.revision = ++m_revision;
								}
								m_wake.notify_all();   // room in the queue

								m_player->Play(item.clip);
								while (!m_player->WaitFinished(20))
								{
									if (m_cancel.IsCancelled())
										return;
								}

								std::unique_lock<std::mutex> lock(m_mutex);
								if (m_cancel.IsCancelled())
									return;
								if (item.pauseSeconds > 0.0)
								{
									m_status.state = EReaderState::Pausing;
									m_status.revision = ++m_revision;
									m_wake.wait_for(lock, std::chrono::duration<double>(item.pauseSeconds), [this]() { return m_cancel.IsCancelled(); });
								}
							}
						}
						catch (const std::exception& exc)
						{
							Fail(exc.what());
						}
					}

				private:
					const tts::ISpeechSynthesizerFactoryPtr m_synthesizerFactory;
					const audio::IAudioPlayerPtr m_player;

					std::mutex m_controlMutex;          // Start / Stop, one at a time
					std::thread m_producer;             // synthesizes ahead
					std::thread m_speaker;              // plays and pauses

					mutable std::mutex m_mutex;         // guards everything below
					std::condition_variable m_wake;
					SReaderConfig m_config;
					common::CCancelFlag m_cancel;
					std::deque<SItem> m_queue;
					bool m_produced = false;            // the whole text is in the queue
					bool m_running = false;
					SReaderStatus m_status;
					uint64_t m_revision = 0;
				};
			}

			IDictationReaderPtr CreateDictationReader(const tts::ISpeechSynthesizerFactoryPtr& synthesizerFactory,
				const audio::IAudioPlayerPtr& player, const SReaderConfig& config)
			{
				return std::make_shared<CDictationReader>(synthesizerFactory, player, config);
			}
		}
	}
}
