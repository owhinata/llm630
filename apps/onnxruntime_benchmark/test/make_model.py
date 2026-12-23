#!/usr/bin/env python3
"""Makes stub.onnx and plain.onnx, the models of the tests on the PC. Needs the package onnx.

stub.onnx: a picture goes to a node EPContext, which stub.axmodel stands for,
and one of its two results goes on to a node for the CPU. The node names its
results in the other order than stub.axmodel, and its input by another name.

plain.onnx: a model that is not compiled, with nodes for the CPU only.
"""
import os

import onnx
from onnx import TensorProto, helper

node = helper.make_node(
    "EPContext", ["picture"], ["boxes", "scores"], name="axera",
    domain="com.microsoft", main_context=1, embed_mode=0,
    ep_cache_context="stub.axmodel", source="AxeraExecutionProvider")
graph = helper.make_graph(
    [node, helper.make_node("Neg", ["scores"], ["negative"], name="cpu")],
    "stub",
    [helper.make_tensor_value_info("picture", TensorProto.UINT8, [1, 2, 2, 3])],
    [helper.make_tensor_value_info("boxes", TensorProto.FLOAT, [1, 3, 4]),
     helper.make_tensor_value_info("negative", TensorProto.FLOAT, [1, 3, 2])],
    value_info=[
        helper.make_tensor_value_info("scores", TensorProto.FLOAT, [1, 3, 2])])
model = helper.make_model(graph, opset_imports=[
    helper.make_opsetid("", 17), helper.make_opsetid("com.microsoft", 1)])
model.ir_version = 8
onnx.save(model, os.path.join(os.path.dirname(__file__), "stub.onnx"))

graph = helper.make_graph(
    [helper.make_node("Cast", ["picture"], ["float"], name="float",
                      to=TensorProto.FLOAT),
     helper.make_node("Neg", ["float"], ["negative"], name="cpu")],
    "plain",
    [helper.make_tensor_value_info("picture", TensorProto.UINT8, [1, 2, 2, 3])],
    [helper.make_tensor_value_info("negative", TensorProto.FLOAT, [1, 2, 2, 3])])
model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)])
model.ir_version = 8
onnx.save(model, os.path.join(os.path.dirname(__file__), "plain.onnx"))
