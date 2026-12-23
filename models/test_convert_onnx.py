#!/usr/bin/env python3
"""Checks convert_onnx.py with small models that it makes itself.

Usage: models/build.sh test

It needs neither Pulsar2 nor a board: it runs prepare and wrap, and compares what the models
give in ONNX Runtime on the CPU.
"""
import sys
import tempfile
import zipfile

import cv2
import numpy as np
import onnx
import onnxruntime
from onnx import TensorProto, helper, numpy_helper

import convert_onnx

SIZE = 64   # a random picture of this size has the value 255 somewhere
HALF = ["--mean", "127.5", "127.5", "127.5", "--std", "127.5", "127.5", "127.5"]


def value(name, kind, shape):
    return helper.make_tensor_value_info(name, kind, shape)


def constant(name, data, kind=np.float32):
    return numpy_helper.from_array(np.asarray(data, kind), name)


def model_of(nodes, inputs, outputs, constants=(), opset=17):
    graph = helper.make_graph(nodes, "test", inputs, outputs, list(constants))
    model = helper.make_model(
        graph, opset_imports=[helper.make_opsetid("", opset)])
    model.ir_version = 9 if opset > 17 else 8
    onnx.checker.check_model(model, full_check=True)
    return model


def copy_of(model):
    return onnx.ModelProto.FromString(model.SerializeToString())


def results(model, data):
    options = onnxruntime.SessionOptions()
    options.log_severity_level = 3
    session = onnxruntime.InferenceSession(model.SerializeToString(), options)
    return session.run(None, {model.graph.input[0].name: data})


def same(model, other, data, other_data=None):
    """Exits unless both models give the same, in shape and values."""
    found = results(other, data if other_data is None else other_data)
    for a, b in zip(results(model, data), found, strict=True):
        assert a.shape == b.shape, (a.shape, b.shape)
        assert np.allclose(a, b, rtol=1e-4, atol=1e-5), np.abs(a - b).max()


def ops(model):
    return [node.op_type for node in model.graph.node]


def convert(work, model, *options, wrap=True):
    """prepare, and wrap, as models/build.sh runs them, without Pulsar2 between them."""
    onnx.save(model, f"{work}/source.onnx")
    with zipfile.ZipFile(f"{work}/images.zip", "w") as images:
        rng = np.random.default_rng(3)
        for i in range(2):
            picture = rng.integers(0, 256, (80, 100, 3)).astype(np.uint8)
            images.writestr(f"{i}.png", cv2.imencode(".png", picture)[1].tobytes())
    steps = [["prepare", f"{work}/source.onnx", f"{work}/images.zip", work, *options]]
    if wrap:
        steps.append(["wrap", work, "test"])
    for step in steps:
        sys.argv = ["convert_onnx.py", *step]
        convert_onnx.main()
    return onnx.load(f"{work}/model.onnx"), \
        onnx.load(f"{work}/test.onnx") if wrap else None


def refused(text, model, *options, **more):
    """Exits unless convert_onnx.py stops with a message that has `text`."""
    with tempfile.TemporaryDirectory() as work:
        try:
            convert(work, model, *options, **more)
        except SystemExit as stop:
            assert text in str(stop.code), stop.code
            return
    raise AssertionError(f"not refused with: {text}")


def test_average():
    """AveragePool gives the same before and after; with dilations it stays as it is."""
    cases = [
        # size, kernel, pads, strides, count_include_pad, dilations, what it becomes
        ((7, 9), (3, 3), (1, 1, 1, 1), (1, 1), 0, None, ["AveragePool", "Mul"]),
        ((7, 9), (3, 3), (1, 1, 1, 1), (2, 2), 0, None, ["AveragePool", "Mul"]),
        ((7, 9), (3, 2), (1, 0, 1, 1), (2, 1), 0, None, ["AveragePool", "Mul"]),
        ((5, 5), (3, 3), (1, 1, 1, 1), (1, 1), 0, (1, 1), ["AveragePool", "Mul"]),
        ((4, 4), (6, 6), (1, 1, 1, 1), (1, 1), 0, None, ["GlobalAveragePool"]),
        ((7, 9), (3, 3), (1, 1, 1, 1), (1, 1), 1, None, None),
        ((7, 9), (3, 3), (0, 0, 0, 0), (1, 1), 0, None, None),
        # 5 x 5 with a window of 3 x 3 that reaches over 5 x 5 gives 3 x 3
        ((5, 5), (3, 3), (1, 1, 1, 1), (1, 1), 0, (2, 2), None),
        ((9, 9), (3, 3), (1, 1, 1, 1), (2, 2), 0, (2, 1), None),
    ]
    rng = np.random.default_rng(4)
    for size, kernel, pads, strides, include, dilations, becomes in cases:
        more = {"dilations": dilations} if dilations else {}
        model = model_of(
            [helper.make_node("Relu", ["x"], ["positive"]),
             helper.make_node("AveragePool", ["positive"], ["y"], name="pool",
                              kernel_shape=kernel, pads=pads, strides=strides,
                              count_include_pad=include, **more)],
            [value("x", TensorProto.FLOAT, [1, 2, *size])],
            [value("y", TensorProto.FLOAT, [1, 2, "h", "w"])], opset=19)
        changed = convert_onnx.split_average(copy_of(model))
        onnx.checker.check_model(changed, full_check=True)
        data = rng.random((1, 2, *size), np.float32)
        same(model, changed, data)
        if dilations == (2, 2):
            assert results(changed, data)[0].shape == (1, 2, 3, 3)
        if becomes:
            assert ops(changed)[1:] == becomes, (ops(changed), becomes)
        else:
            assert changed.graph.node[1] == model.graph.node[1]


def test_lrn():
    """LRN gives the same as the nodes that take its place."""
    def model_with(beta):
        return model_of(
            [helper.make_node("Relu", ["x"], ["positive"]),
             helper.make_node("LRN", ["positive"], ["y"], name="norm", size=5,
                              alpha=0.02, beta=beta, bias=2.0)],
            [value("x", TensorProto.FLOAT, [1, 8, 5, 6])],
            [value("y", TensorProto.FLOAT, [1, 8, 5, 6])])
    model = model_with(0.75)
    changed, wide = convert_onnx.split_lrn(copy_of(model))
    assert "LRN" not in ops(changed) and wide == [("positive", "y")]
    data = (np.random.default_rng(5).random((1, 8, 5, 6), np.float32) - 0.3) * 40
    same(model, changed, data)
    try:
        convert_onnx.split_lrn(model_with(0.5))
    except SystemExit as stop:
        assert "only 0.75" in str(stop.code)
    else:
        raise AssertionError("LRN with beta 0.5 is not refused")


def test_red_first():
    """A Conv with its weights turned gives the same for red first as before for blue first."""
    rng = np.random.default_rng(6)
    model = model_of(
        [helper.make_node("Conv", ["x", "weight"], ["y"], kernel_shape=[3, 3])],
        [value("x", TensorProto.FLOAT, [1, 3, 6, 6])],
        [value("y", TensorProto.FLOAT, [1, 4, 4, 4])],
        [constant("weight", rng.random((4, 3, 3, 3)))])
    changed = convert_onnx.red_first(copy_of(model))
    data = rng.random((1, 3, 6, 6), np.float32)
    same(model, changed, data, np.ascontiguousarray(data[:, ::-1]))


def detector(name=lambda i: f"node{i}", leak=None, kind=TensorProto.UINT8):
    """A small model like a detector, and the tensor of the first part that the last takes.

    The picture itself goes in. The first part makes of it what the network expects
    ("normalized"), the network makes "features", and the last part, which stays for the CPU,
    makes "result" of them. With `leak` the last part also takes a tensor of the first part,
    and gives it times 2 as "extra":
      shape          the shape of the picture: the same for every picture
      peak           the largest value of the picture: 255 for every random picture
      loop-constant  like SSD MobileNet v1: a Loop over the pictures collects a constant
      loop-peak      such a Loop collects the largest value of each picture
      loop-runs      how often such a Loop runs comes from the picture
      loop-carried   such a Loop collects what it has taken from the picture a run before
    """
    rng = np.random.default_rng(7)
    constants = [
        constant("mean", [127.5] * 3), constant("std", [127.5] * 3),
        constant("weight", rng.random((4, 3, 3, 3)) - 0.5),
        constant("one", 1.0), constant("zero", 0.0), constant("two", 2.0),
        constant("two64", 2, np.int64), constant("runs", 2, np.int64),
        constant("second", [1], np.int64),
        constant("yes", True, np.bool_), constant("fixed", [3, 4, 5]),
        constant("thousand", 1000.0), constant("nothing", 0.0),
    ]
    pictures, taken, extra = "float", None, []
    first = [helper.make_node("Cast", ["picture"], ["float"], to=TensorProto.FLOAT)]
    if leak and leak.startswith("loop"):
        # Each of two runs takes the picture and gives it on; `collect` makes what else it
        # gives. The model goes on with the picture of the second run.
        collect, shape = {
            "loop-constant": (helper.make_node("Identity", ["fixed"], ["more"]), [3]),
            "loop-peak": (helper.make_node("ReduceMax", ["each"], ["more"], keepdims=0), []),
            "loop-runs": (helper.make_node("Identity", ["fixed"], ["more"]), [3]),
            "loop-carried": (helper.make_node("Identity", ["carried"], ["more"]), []),
        }[leak]
        carried = leak == "loop-carried"
        body = helper.make_graph(
            [helper.make_node("Identity", ["go"], ["go_on"]),
             helper.make_node("Gather", ["float", "zero64"], ["each"], axis=0),
             helper.make_node("ReduceMax", ["each"], ["largest"], keepdims=0),
             helper.make_node("Add", ["carried" if carried else "nothing", "largest"],
                              ["carried_on"]),
             collect],
            "body",
            [value("i", TensorProto.INT64, []), value("go", TensorProto.BOOL, [])]
            + [value("carried", TensorProto.FLOAT, [])] * carried,
            [value("go_on", TensorProto.BOOL, [])]
            + [value("carried_on", TensorProto.FLOAT, [])] * carried
            + [value("each", TensorProto.FLOAT, [SIZE, SIZE, 3]),
               value("more", TensorProto.FLOAT, shape)],
            [constant("zero64", 0, np.int64)])
        go = "yes"
        if leak == "loop-runs":
            first += [helper.make_node("ReduceMax", ["float"], ["brightest"], keepdims=0),
                      helper.make_node("Less", ["brightest", "thousand"], ["small"])]
            go = "small"
        first.append(helper.make_node(
            "Loop", ["runs", go] + ["nothing"] * carried,
            ["end"] * carried + ["all", "taken"], body=body))
        first.append(helper.make_node("Gather", ["all", "second"], ["pictures"], axis=0))
        pictures, taken = "pictures", "taken"
    first += [helper.make_node("Sub", [pictures, "mean"], ["centred"]),
              helper.make_node("Div", ["centred", "std"], ["divided"])]
    if leak == "shape":
        first += [helper.make_node("Shape", ["float"], ["taken"]),
                  helper.make_node("Reshape", ["divided", "taken"], ["normalized"])]
        taken = "taken"
    elif leak == "peak":
        first += [helper.make_node("ReduceMax", ["float"], ["taken"], keepdims=0),
                  helper.make_node("Mul", ["taken", "zero"], ["no"]),
                  helper.make_node("Add", ["divided", "no"], ["normalized"])]
        taken = "taken"
    else:
        first.append(helper.make_node("Identity", ["divided"], ["normalized"]))
    network = [
        helper.make_node("Transpose", ["normalized"], ["planes"], perm=[0, 3, 1, 2]),
        helper.make_node("Conv", ["planes", "weight"], ["conv"], kernel_shape=[3, 3]),
        helper.make_node("Relu", ["conv"], ["features"]),
    ]
    last = [helper.make_node("ReduceMax", ["features"], ["peaks"], axes=[2, 3], keepdims=0),
            helper.make_node("Add", ["peaks", "one"], ["result"])]
    outputs = [value("result", TensorProto.FLOAT, [1, 4])]
    if taken:
        last.append(helper.make_node(
            "Mul", [taken, "two64" if leak == "shape" else "two"], ["extra"]))
        sizes = {"shape": [4], "peak": []}
        outputs.append(value(
            "extra", TensorProto.INT64 if leak == "shape" else TensorProto.FLOAT,
            sizes[leak] if leak in sizes else [2, *shape]))
    nodes = first + network + last
    for i, node in enumerate(nodes):
        node.name = name(i)
    model = model_of(nodes, [value("picture", kind, [1, SIZE, SIZE, 3])], outputs,
                     constants)
    return model, taken


def split(model):
    """The model, converted with the network for the NPU: that part, and what wraps it."""
    with tempfile.TemporaryDirectory() as work:
        return convert(work, model, *HALF, "--start", "normalized", "--end", "features")


def test_names():
    """Nodes without names are told apart all the same."""
    for name in (lambda i: f"node{i}", lambda i: ""):
        model, _ = detector(name)
        part, wrapped = split(model)
        assert "Conv" in ops(part) and "ReduceMax" not in ops(part), ops(part)
        # The last part is all there, and the first part is gone.
        assert ops(wrapped) == ["EPContext", "ReduceMax", "Add"], ops(wrapped)
        assert [o.name for o in wrapped.graph.output] == ["result"]
        assert not {"result", "peaks"} & {i.name for i in wrapped.graph.initializer}


def test_constants():
    """What the last part takes of the first stays only when no picture can change it."""
    rng = np.random.default_rng(8)
    pictures = [rng.integers(0, 256, (1, SIZE, SIZE, 3)).astype(np.uint8) for _ in range(2)]
    black = np.zeros((1, SIZE, SIZE, 3), np.uint8)
    for leak, stays in (("shape", [1, SIZE, SIZE, 3]), ("loop-constant", [[3, 4, 5]] * 2)):
        model, taken = detector(leak=leak)
        _, wrapped = split(model)
        found = {i.name: numpy_helper.to_array(i) for i in wrapped.graph.initializer}
        assert np.array_equal(found[taken], stays), (leak, found[taken])
        assert ops(wrapped) == ["EPContext", "ReduceMax", "Add", "Mul"], ops(wrapped)
        assert "Loop" not in ops(wrapped)
    for leak in ("peak", "loop-peak", "loop-runs", "loop-carried"):
        model, taken = detector(leak=leak)
        if leak != "loop-runs":
            # The trap: random pictures give the same, and a black picture gives another.
            first, second, other = [convert_onnx.run(model, p, [taken])[0]
                                    for p in (*pictures, black)]
            assert np.array_equal(first, second) and not np.array_equal(first, other), leak
        with tempfile.TemporaryDirectory() as work:
            convert(work, model, *HALF, "--start", "normalized", "--end", "features",
                    wrap=False)
            try:
                sys.argv = ["convert_onnx.py", "wrap", work, "test"]
                convert_onnx.main()
            except SystemExit as stop:
                assert f"needs {taken}, which is made from the picture" in str(stop.code), \
                    (leak, stop.code)
            else:
                raise AssertionError(f"{leak}: a value from the picture stays as a constant")


def test_inputs():
    """The two kinds of models, and --size for a model that does not say the size."""
    rng = np.random.default_rng(9)

    def whole(kind, shape):
        return model_of(
            [helper.make_node("Conv", ["x", "weight"], ["conv"], kernel_shape=[3, 3]),
             helper.make_node("GlobalAveragePool", ["conv"], ["y"])],
            [value("x", kind, shape)], [value("y", TensorProto.FLOAT, ["n", 4, 1, 1])],
            [constant("weight", rng.random((4, 3, 3, 3)) - 0.5)])

    for shape, options in ((["n", 3, "h", "w"], ["--size", "32", "48"]),
                           ([1, 3, 32, 48], []), ([1, 3, 32, 48], ["--size", "32", "48"])):
        with tempfile.TemporaryDirectory() as work:
            part, wrapped = convert(work, whole(TensorProto.FLOAT, shape), *options)
        assert convert_onnx.shape_of(part.graph.input[0]) == [1, 3, 32, 48]
        assert convert_onnx.shape_of(wrapped.graph.input[0]) == [1, 32, 48, 3]
        assert ops(wrapped) == ["EPContext"]
    refused("use --size", whole(TensorProto.FLOAT, ["n", 3, "h", "w"]), wrap=False)
    refused("not of what --size says", whole(TensorProto.FLOAT, [1, 3, 32, 48]),
            "--size", "16", "16", wrap=False)
    refused("not that of one picture", whole(TensorProto.FLOAT, [2, 3, 32, 48]), wrap=False)
    # Models that take the picture itself, which is for --start
    model = whole(TensorProto.FLOAT, [1, 3, 32, 48])
    model.graph.input[0].CopyFrom(value("x", TensorProto.FLOAT, [1, 32, 48, 3]))
    refused("use --start", model, wrap=False)
    model.graph.input[0].CopyFrom(value("x", TensorProto.UINT8, [1, 3, 32, 48]))
    refused("use --start", model, wrap=False)
    # With --start the model takes the picture itself.
    refused("not a picture with 8 bits", detector(kind=TensorProto.FLOAT)[0], *HALF,
            "--start", "normalized", "--end", "features", wrap=False)


def main():
    for name, test in sorted(globals().items()):
        if name.startswith("test_"):
            test()
            print(f"ok      {name}")
    print("convert_onnx.py does what it should")


if __name__ == "__main__":
    main()
