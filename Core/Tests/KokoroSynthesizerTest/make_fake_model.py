"""A stand-in for Kokoro's ONNX graph with the same interface, for KokoroSynthesizerTest:
    input_ids int64 [1, n], style float [1, 256], speed float [1]  ->  waveform float [n]
    waveform[i] = input_ids[i] * speed + sum(style)
so the test can read back which tokens, style row and speed the synthesizer passed.

    pip install onnx
    python make_fake_model.py fake_kokoro/onnx/model.onnx
"""
import sys
from pathlib import Path

import onnx
from onnx import TensorProto, helper

graph = helper.make_graph(
    [
        helper.make_node("Cast", ["input_ids"], ["ids_f"], to=TensorProto.FLOAT),
        helper.make_node("Mul", ["ids_f", "speed"], ["scaled"]),
        helper.make_node("ReduceSum", ["style"], ["style_sum"], keepdims=0),
        helper.make_node("Add", ["scaled", "style_sum"], ["summed"]),
        helper.make_node("Constant", [], ["flat"], value=helper.make_tensor("flat_shape", TensorProto.INT64, [1], [-1])),
        helper.make_node("Reshape", ["summed", "flat"], ["waveform"]),
    ],
    "fake_kokoro",
    [helper.make_tensor_value_info("input_ids", TensorProto.INT64, [1, "n"]),
     helper.make_tensor_value_info("style", TensorProto.FLOAT, [1, 256]),
     helper.make_tensor_value_info("speed", TensorProto.FLOAT, [1])],
    [helper.make_tensor_value_info("waveform", TensorProto.FLOAT, ["samples"])],
)
model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 13)])
model.ir_version = 8
onnx.checker.check_model(model)
out = Path(sys.argv[1])
out.parent.mkdir(parents=True, exist_ok=True)
onnx.save(model, out)
print(out, out.stat().st_size, "bytes")
