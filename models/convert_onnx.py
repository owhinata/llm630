#!/usr/bin/env python3
"""Prepares an ONNX model for Pulsar2 and wraps the compiled model for ONNX Runtime.

Usage: convert_onnx.py prepare MODEL.onnx IMAGES.zip DIR [OPTIONS]
       convert_onnx.py wrap DIR NAME

prepare makes DIR/model.onnx, config.json and calibration.tar for "pulsar2 build". The compiled
model takes a picture as it comes from a camera: 8 bits, height x width x 3, red first.
MODEL is one of two kinds:
  - without --start: its input is float, 1 x 3 x height x width, the picture after --mean and
    --std. All of it goes to the NPU.
  - with --start and --end: its input is the picture itself, 8 bits, 1 x height x width x 3.
    Only the part between the two goes to the NPU.
  --format RGB|BGR    order of the colours that MODEL expects (default RGB)
  --mean R G B        what MODEL expects subtracted from the picture (0-255) ...
  --std R G B         ... and what the result divided by (default: 0 0 0 and 255 255 255)
  --start TENSOR      only the part of MODEL from this tensor to --end goes to the NPU. MODEL must
                      make TENSOR from the picture as --mean and --std say; prepare checks that.
                      The NPU does that part, too.
  --end TENSOR...     the part of MODEL after these tensors stays for the CPU. A name may have
                      "*" for the part that tf2onnx numbers.
  --size HEIGHT WIDTH the size of the picture, when the input of MODEL does not say it
  --method NAME       how Pulsar2 chooses the 8-bit ranges (default MinMax)
It writes LRN, and AveragePool that leaves its padding out, with other nodes that give the same:
Pulsar2 cannot compile them for the NPU as they are. For --format BGR it turns the weights of the
first Conv, so that the part for the NPU takes red first: Pulsar2 does not change the order.

wrap makes DIR/NAME.onnx: the model as ONNX Runtime with the execution provider of
apps/onnxruntime_benchmark runs it. Its node EPContext names NAME.axmodel, which must be next
to it, and takes the place of the part for the NPU.
"""
import argparse
import fnmatch
import io
import json
import sys
import tarfile
import zipfile

import cv2
import numpy as np
import onnx
import onnxruntime
import onnxslim
from onnx import TensorProto, helper, numpy_helper

PICTURES = 64
SOURCE = "AxeraExecutionProvider"   # the name of the execution provider


def shape_of(value):
    return [d.dim_value if d.HasField("dim_value") else 0
            for d in value.type.tensor_type.shape.dim]


def key(node):
    """What tells a node from every other: the first tensor that it makes.

    The names of nodes do not: they can be missing.
    """
    return next(out for out in node.output if out)


def run(model, picture, tensors):
    """What `tensors` of `model` are for `picture`."""
    model = onnx.ModelProto.FromString(model.SerializeToString())
    del model.graph.output[:]
    model.graph.output.extend(onnx.ValueInfoProto(name=t) for t in tensors)
    options = onnxruntime.SessionOptions()
    options.log_severity_level = 3
    session = onnxruntime.InferenceSession(model.SerializeToString(), options)
    return session.run(None, {model.graph.input[0].name: picture})


def tensor(model, pattern):
    """The one tensor of `model` with a name like `pattern`."""
    names = [out for node in model.graph.node for out in node.output
             if fnmatch.fnmatchcase(out, pattern)]
    if len(names) != 1:
        sys.exit(f"{len(names)} tensors are named {pattern}")
    return names[0]


def split_lrn(model):
    """LRN as Mul, Conv, Sqrt and Div, which give the same: Pulsar2 has no LRN.

    LRN divides each value by (bias + alpha / size * the sum of the squares of
    the `size` channels around it) ** beta. The Conv with a kernel of 1 x 1
    makes that sum, and adds bias. beta must be 0.75: the power is the square
    root times the square root of that.

    Also returns the tensors before and after each: between them the numbers
    need 16 bits. The sums are 1 nearly everywhere and large in a few places,
    and with 8 bits for that range the values near 1 become 0. Pow is not in
    it because the compiled Pow gave wrong numbers with 16 bits.
    """
    shapes = {v.name: shape_of(v)
              for v in onnx.shape_inference.infer_shapes(model).graph.value_info}
    nodes, ranges = [], []
    for node in model.graph.node:
        if node.op_type != "LRN":
            nodes.append(node)
            continue
        ranges.append((node.input[0], node.output[0]))
        attrs = {a.name: helper.get_attribute_value(a) for a in node.attribute}
        size = attrs["size"]
        alpha, beta = attrs.get("alpha", 1e-4), attrs.get("beta", 0.75)
        if abs(beta - 0.75) > 1e-6:
            sys.exit(f"{node.name}: LRN with beta {beta:g}; only 0.75 is done")
        entry, out = node.input[0], node.output[0]
        channels = shapes[entry][1]
        weight = np.zeros((channels, channels, 1, 1), np.float32)
        for c in range(channels):
            first = max(0, c - (size - 1) // 2)
            last = min(channels - 1, c + size // 2)
            weight[c, first:last + 1] = alpha / size
        model.graph.initializer.extend([
            numpy_helper.from_array(weight, f"{out}/weight"),
            numpy_helper.from_array(
                np.full(channels, attrs.get("bias", 1.0), np.float32),
                f"{out}/bias"),
        ])
        nodes.extend([
            helper.make_node("Mul", [entry, entry], [f"{out}/square"],
                             name=f"{out}/square"),
            helper.make_node("Conv", [f"{out}/square", f"{out}/weight",
                                      f"{out}/bias"], [f"{out}/sum"],
                             name=f"{out}/sum", kernel_shape=[1, 1]),
            helper.make_node("Sqrt", [f"{out}/sum"], [f"{out}/root"],
                             name=f"{out}/root"),
            helper.make_node("Sqrt", [f"{out}/root"], [f"{out}/root2"],
                             name=f"{out}/root2"),
            helper.make_node("Mul", [f"{out}/root", f"{out}/root2"],
                             [f"{out}/power"], name=f"{out}/power"),
            helper.make_node("Div", [entry, f"{out}/power"], [out],
                             name=f"{out}/divide"),
        ])
    del model.graph.node[:]
    model.graph.node.extend(nodes)
    return model, ranges


def split_average(model):
    """AveragePool that leaves its padding out of the average, in a form for the NPU.

    Pulsar2 gives such a node to the CPU, in the middle of the compiled model.
    The same result comes from an average with the padding (zeros), times
    window / what of the window is in the picture, which is a constant for
    each place. Where one window takes everything, it is GlobalAveragePool.
    A node with dilations, ceil_mode or auto_pad stays as it is.
    """
    shapes = {v.name: shape_of(v)
              for v in onnx.shape_inference.infer_shapes(model).graph.value_info}
    nodes = []
    for node in model.graph.node:
        attrs = {a.name: helper.get_attribute_value(a) for a in node.attribute}
        pads = attrs.get("pads", [0, 0, 0, 0])
        if node.op_type != "AveragePool" or not any(pads) \
                or attrs.get("count_include_pad") or attrs.get("ceil_mode") \
                or attrs.get("auto_pad", b"NOTSET") != b"NOTSET" \
                or any(d != 1 for d in attrs.get("dilations", [])) \
                or len(pads) != 4 or 0 in shapes.get(node.input[0], [0]):
            nodes.append(node)
            continue
        kernel, strides = attrs["kernel_shape"], attrs.get("strides", [1, 1])
        counts = []     # how much of each window is in the picture, per axis
        for axis in range(2):
            size = shapes[node.input[0]][2 + axis]
            places = (size + pads[axis] + pads[2 + axis] - kernel[axis]) \
                // strides[axis] + 1
            first = [i * strides[axis] - pads[axis] for i in range(places)]
            counts.append(np.array([min(f + kernel[axis], size) - max(f, 0)
                                    for f in first], np.float32))
        count = np.outer(*counts)
        entry, out = node.input[0], node.output[0]
        if count.size == 1 and count[0, 0] == np.prod(shapes[entry][2:]):
            nodes.append(helper.make_node("GlobalAveragePool", [entry], [out],
                                          name=node.name))
            continue
        model.graph.initializer.append(numpy_helper.from_array(
            (kernel[0] * kernel[1] / count)[None, None], f"{out}/scale"))
        nodes.extend([
            helper.make_node("AveragePool", [entry], [f"{out}/padded"],
                             name=node.name, kernel_shape=kernel, pads=pads,
                             strides=strides, count_include_pad=1),
            helper.make_node("Mul", [f"{out}/padded", f"{out}/scale"], [out],
                             name=f"{node.name}/scale"),
        ])
    del model.graph.node[:]
    model.graph.node.extend(nodes)
    return model


def red_first(part):
    """A part that expects blue first, changed to expect red first.

    Pulsar2 does not change the order of the colours: with tensor_format BGR
    and src_format RGB the compiled model took the picture as it came. A Conv
    gives the same for the other order with its weights in the other order.
    """
    entry = part.graph.input[0].name
    weights = {i.name: i for i in part.graph.initializer}
    turned = {}
    for node in part.graph.node:
        if entry not in node.input:
            continue
        attrs = {a.name: helper.get_attribute_value(a) for a in node.attribute}
        if node.op_type != "Conv" or entry in node.input[1:] \
                or node.input[1] not in weights or attrs.get("group", 1) != 1:
            sys.exit(f"--format BGR: {node.name} ({node.op_type}) takes the"
                     " picture; only a Conv with its own weights can")
        name = node.input[1]
        if name not in turned:
            turned[name] = f"{name}/rgb"
            part.graph.initializer.append(numpy_helper.from_array(
                np.ascontiguousarray(
                    numpy_helper.to_array(weights[name])[:, ::-1]),
                turned[name]))
        node.input[1] = turned[name]
    return part


def normalized(picture, args, layout):
    """`picture` (1 x height x width x 3, RGB) as the model expects it."""
    data = (picture[0].astype(np.float32) - np.float32(args.mean)) \
        / np.float32(args.std)
    if args.format == "BGR":
        data = data[:, :, ::-1]
    if layout == "NCHW":
        data = data.transpose(2, 0, 1)
    return np.ascontiguousarray(data[None])


def size_of(entry, found, args):
    """Height and width: what the input says (`found`), or --size where it does not."""
    size = [d or s for d, s in zip(found, args.size or [0, 0])]
    if 0 in size:
        sys.exit(f"{entry.name} does not say the size of the picture; use --size")
    if args.size and size != list(args.size):
        sys.exit(f"{entry.name} takes a picture of {size[0]} x {size[1]}, not"
                 " of what --size says")
    return size


def npu_part(model, args):
    """The part for the NPU as a model with the input 1 x 3 x height x width, and its nodes."""
    entry = model.graph.input[0]
    shape = shape_of(entry)
    kind = entry.type.tensor_type.elem_type
    if len(shape) != 4 or shape[0] > 1:
        sys.exit(f"{entry.name} has the shape {shape}, not that of one picture")
    if not args.start:
        if kind != TensorProto.FLOAT or shape[1] != 3:
            sys.exit(f"{entry.name} is not float with the shape 1 x 3 x height"
                     f" x width ({shape}); for a model that takes the picture"
                     " itself, use --start")
        entry.CopyFrom(helper.make_tensor_value_info(
            entry.name, kind, [1, 3, *size_of(entry, shape[2:], args)]))
        return model, [key(n) for n in model.graph.node]

    args.start = tensor(model, args.start)
    args.end = [tensor(model, name) for name in args.end]
    # What the model makes of a picture at --start says its shape and layout,
    # and whether --mean, --std and --format are right.
    if kind != TensorProto.UINT8 or shape[3] != 3:
        sys.exit(f"{entry.name} is not a picture with 8 bits and the shape"
                 f" 1 x height x width x 3 ({shape}); --start is for a model"
                 " that takes the picture itself")
    size = size_of(entry, shape[1:3], args)
    entry.CopyFrom(helper.make_tensor_value_info(entry.name, kind,
                                                 [1, *size, 3]))
    picture = np.random.default_rng(0).integers(
        0, 256, (1, *size, 3)).astype(np.uint8)
    found = run(model, picture, [args.start])[0]
    layout = "NCHW" if found.shape[1] == 3 else "NHWC"
    expected = normalized(picture, args, layout)
    if found.shape != expected.shape:
        sys.exit(f"{args.start} has the shape {list(found.shape)},"
                 f" not {list(expected.shape)}")
    error = float(np.abs(found - expected).max())
    if error > 1e-3 * float(np.ptp(expected)):
        sys.exit(f"{args.start} is not the picture with --mean, --std and"
                 f" --format: it differs by up to {error:.4g}")

    model = onnx.shape_inference.infer_shapes(model)
    part = onnx.utils.Extractor(model).extract_model([args.start], args.end)
    names = [key(n) for n in part.graph.node]
    # The shapes in the model may be from before the size was known.
    del part.graph.value_info[:]
    for value in part.graph.output:
        value.type.tensor_type.ClearField("shape")
    shape = list(found.shape)
    if layout == "NHWC":
        # Pulsar2 reads the pictures for the quantization only for an input
        # of 1 x 3 x height x width.
        part.graph.node.insert(0, helper.make_node(
            "Transpose", [f"{args.start}/nchw"], [args.start],
            name=f"{args.start}/nhwc", perm=[0, 2, 3, 1]))
        shape = [1, 3, *shape[1:3]]
    part.graph.input[0].CopyFrom(helper.make_tensor_value_info(
        part.graph.node[0].input[0] if layout == "NHWC" else args.start,
        TensorProto.FLOAT, shape))
    return part, names


def crop(image, height, width):
    """The middle of a picture, as large as possible, at height x width."""
    h, w = image.shape[:2]
    scale = max(height / h, width / w)
    image = cv2.resize(image, (max(width, round(w * scale)),
                               max(height, round(h * scale))),
                       interpolation=cv2.INTER_AREA)
    top = (image.shape[0] - height) // 2
    left = (image.shape[1] - width) // 2
    return image[top:top + height, left:left + width]


def prepare(args):
    model = onnx.load(args.model)
    if bool(args.start) != bool(args.end):
        sys.exit("--start and --end go together")
    part, nodes = npu_part(model, args)
    # The whole model, for wrap
    onnx.save(model, f"{args.dir}/whole.onnx")
    if args.format == "BGR":
        part = red_first(part)
    part, wide = split_lrn(split_average(part))
    # onnxslim works out what the model works out from the shape of its input.
    part = onnxslim.slim(part)
    part = onnx.shape_inference.infer_shapes(part, strict_mode=True)
    tensors = {out for node in part.graph.node for out in node.output} \
        | {part.graph.input[0].name}
    for name in sum(wide, ()):
        if name not in tensors:
            sys.exit(f"onnxslim has removed {name}, which is next to an LRN")
    for out in part.graph.output:
        if 0 in shape_of(out) or not shape_of(out):
            sys.exit(f"the size of the output {out.name} is not known")
    entry = part.graph.input[0]
    height, width = shape_of(entry)[2:]
    onnx.save(part, f"{args.dir}/model.onnx")

    with zipfile.ZipFile(args.images) as source, \
            tarfile.open(f"{args.dir}/calibration.tar", "w") as tar:
        names = sorted(n for n in source.namelist()
                       if n.lower().endswith((".jpg", ".jpeg", ".png")))
        for i, name in enumerate(names[:PICTURES]):
            image = cv2.imdecode(np.frombuffer(source.read(name), np.uint8),
                                 cv2.IMREAD_COLOR)
            data = cv2.imencode(".png", crop(image, height, width))[1].tobytes()
            info = tarfile.TarInfo(f"{i:03}.png")
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))

    # The part takes red first here, whatever the model does (red_first).
    config = {
        "model_type": "ONNX",
        "target_hardware": "AX620E",
        "quant": {
            "input_configs": [{
                "tensor_name": entry.name,
                "calibration_dataset": "calibration.tar",
                "calibration_size": -1,
                "calibration_mean": args.mean,
                "calibration_std": args.std,
            }],
            "calibration_method": args.method,
        },
        "input_processors": [{
            "tensor_name": entry.name,
            "tensor_format": "RGB",
            "src_format": "RGB",
            "src_dtype": "U8",
            "src_layout": "NHWC",
        }],
    }
    if wide:
        config["quant"]["layer_configs"] = [
            {"start_tensor_names": [first], "end_tensor_names": [last],
             "data_type": "U16"} for first, last in wide]
    with open(f"{args.dir}/config.json", "w") as file:
        json.dump(config, file, indent=2)
    with open(f"{args.dir}/wrap.json", "w") as file:
        json.dump({"start": args.start, "input": entry.name,
                   "size": [height, width], "nodes": nodes,
                   "outputs": [o.name for o in part.graph.output]}, file)


def graphs_of(node):
    """The graphs inside a node (the body of a Loop, for example)."""
    graphs = []
    for attribute in node.attribute:
        graphs.extend(attribute.graphs)
        if attribute.HasField("g"):
            graphs.append(attribute.g)
    return graphs


def inputs_of(node):
    """What a node takes, with what the graphs inside it take from outside."""
    names = set(node.input)
    for graph in graphs_of(node):
        own = {i.name for i in graph.input} \
            | {i.name for i in graph.initializer} \
            | {out for inner in graph.node for out in inner.output}
        for inner in graph.node:
            names |= inputs_of(inner) - own
    return names - {""}


def before(graph, tensor):
    """The nodes that `tensor` is made from, each as key() names it."""
    made_by = {out: node for node in graph.node for out in node.output if out}
    found, todo = set(), [tensor]
    while todo:
        node = made_by.get(todo.pop())
        if node is None or key(node) in found:
            continue
        found.add(key(node))
        todo.extend(inputs_of(node))
    return found


RANDOM = {"RandomNormal", "RandomNormalLike", "RandomUniform",
          "RandomUniformLike", "Multinomial", "Bernoulli"}


def has_random(node):
    return node.op_type in RANDOM or any(
        has_random(inner) for graph in graphs_of(node) for inner in graph.node)


def fixed_shapes(model):
    """The tensors with a shape that follows from the shape of the input alone."""
    model = onnx.ModelProto.FromString(model.SerializeToString())
    del model.graph.value_info[:]   # only what follows, not what the file says
    graph = onnx.shape_inference.infer_shapes(model).graph
    return {v.name for v in [*graph.input, *graph.value_info]
            if v.type.tensor_type.HasField("shape") and 0 not in shape_of(v)} \
        | {i.name for i in graph.initializer}


def changing(graph, changes, fixed):
    """`changes` and the tensors of `graph` that can change with them.

    `changes` are tensors that can be different from one picture to the next,
    `fixed` those with a shape that cannot. What a node makes changes when
    something that it takes changes, in the graphs inside it, too. Shape and
    Size of a tensor in `fixed` do not change. For a Loop each result counts
    for itself. What is not in the result is the same for every picture.
    """
    changes = set(changes)
    for node in graph.node:
        if node.op_type in ("Shape", "Size") and node.input[0] in fixed:
            continue
        if node.op_type == "Loop" and not has_random(node):
            changes |= changing_loop(node, changes, fixed)
        elif has_random(node) or inputs_of(node) & changes:
            changes |= set(node.output)
    return changes


def changing_loop(node, changes, fixed):
    """The results of a Loop that can change with `changes` (see changing)."""
    body = next(a.g for a in node.attribute if a.name == "body")
    # The body takes the number of the run, whether to go on, and values
    # that go from run to run; it gives whether to go on, these values for
    # the next run, and values that the Loop collects from all runs.
    carried = [i.name for i in body.input[2:]]
    after = [o.name for o in body.output[1:1 + len(carried)]]
    collected = [o.name for o in body.output[1 + len(carried):]]
    inner = set(changes) | {name for name, first
                            in zip(carried, node.input[2:]) if first in changes}
    while True:
        found = changing(body, inner, fixed)
        more = {name for name, out in zip(carried, after) if out in found}
        if more <= inner:
            break
        inner |= more
    # With the number of runs every result changes.
    runs = bool(set(node.input[:2]) & changes) or body.output[0].name in found
    hits = [runs or name in found or out in found
            for name, out in zip(carried, after)] \
        + [runs or out in found for out in collected]
    return {out for out, hit in zip(node.output, hits) if hit and out}


def check_cpu_part(whole, wrapped, ends):
    """Exits unless the part for the CPU makes of `ends` what the whole model makes."""
    size = shape_of(wrapped.graph.input[0])
    picture = np.random.default_rng(2).integers(0, 256, size).astype(np.uint8)
    results = [o.name for o in whole.graph.output]
    expected = run(whole, picture, results + list(ends))
    feeds = dict(zip(ends, expected[len(results):]))
    feeds[wrapped.graph.input[0].name] = picture

    cpu = onnx.ModelProto.FromString(wrapped.SerializeToString())
    nodes = [n for n in cpu.graph.node if n.op_type != "EPContext"]
    del cpu.graph.node[:]
    cpu.graph.node.extend(nodes)
    cpu.graph.input.extend(v for v in cpu.graph.value_info if v.name in ends)
    del cpu.graph.value_info[:]
    options = onnxruntime.SessionOptions()
    options.log_severity_level = 3
    found = onnxruntime.InferenceSession(
        cpu.SerializeToString(), options).run(results, feeds)
    for name, a, b in zip(results, expected, found):
        if a.shape != b.shape or not np.allclose(a, b, equal_nan=True):
            sys.exit(f"the part for the CPU gives another {name} than the model")


def wrap(args):
    with open(f"{args.dir}/wrap.json") as file:
        info = json.load(file)
    part = onnx.load(f"{args.dir}/model.onnx")
    height, width = info["size"]
    outputs = {o.name: o for o in part.graph.output}

    node = helper.make_node(
        "EPContext", [info["input"]], info["outputs"], name="axera",
        domain="com.microsoft", main_context=1, embed_mode=0,
        ep_cache_context=f"{args.name}.axmodel", source=SOURCE,
        partition_name=args.name, ep_sdk_version="Pulsar2 8.0")
    picture = helper.make_tensor_value_info(
        info["input"], TensorProto.UINT8, [1, height, width, 3])
    if not info["start"]:
        graph = helper.make_graph([node], args.name, [picture],
                                  list(outputs.values()))
        model = helper.make_model(graph, opset_imports=[
            helper.make_opsetid("", 17), helper.make_opsetid("com.microsoft", 1)])
        model.ir_version = 8
    else:
        model = onnx.load(f"{args.dir}/whole.onnx")
        graph = model.graph
        entry = graph.input[0].name
        if graph.input[0].type.tensor_type.elem_type != TensorProto.UINT8:
            sys.exit(f"{entry} is not a picture with 8 bits")
        gone = set(info["nodes"]) | before(graph, info["start"])
        kept = [n for n in graph.node if key(n) not in gone]
        made = {name for n in kept for name in n.output} | set(info["outputs"])
        used = set().union(*(inputs_of(n) for n in kept)) \
            | {o.name for o in graph.output}
        missing = sorted(used - made - {entry, ""}
                         - {i.name for i in graph.initializer})
        # What the part for the CPU needs of the part that the NPU now does:
        # the size of the picture, for example. Only what is the same for
        # every picture can stay, as a constant. That the model gives the
        # same for some pictures does not show that; that nothing leads to
        # it from the values of the picture does.
        given = {i.name for i in graph.input} \
            - {i.name for i in graph.initializer}
        changes = changing(graph, given, fixed_shapes(model))
        rng = np.random.default_rng(1)
        values = [run(model, rng.integers(0, 256, (1, height, width, 3))
                      .astype(np.uint8), missing) if missing else []
                  for _ in range(2)]
        for name, first, second in zip(missing, *values):
            if name in changes or not np.array_equal(first, second):
                sys.exit(f"the part for the CPU needs {name},"
                         " which is made from the picture; move --start or --end")
            graph.initializer.append(numpy_helper.from_array(first, name))
        node.input[0] = entry
        picture.name = entry
        del graph.node[:]
        graph.node.extend([node] + kept)
        del graph.input[:]
        graph.input.append(picture)
        keep = [i for i in graph.initializer if i.name in used]
        del graph.initializer[:]
        graph.initializer.extend(keep)
        # ONNX Runtime cannot work out what EPContext gives.
        del graph.value_info[:]
        graph.value_info.extend(outputs.values())
        if all(o.domain != "com.microsoft" for o in model.opset_import):
            model.opset_import.append(helper.make_opsetid("com.microsoft", 1))
        check_cpu_part(onnx.load(f"{args.dir}/whole.onnx"), model, info["outputs"])
    model.producer_name = "llm630 models/convert_onnx.py"
    onnx.save(model, f"{args.dir}/{args.name}.onnx")


def main():
    parser = argparse.ArgumentParser(usage=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    p = commands.add_parser("prepare")
    p.add_argument("model")
    p.add_argument("images")
    p.add_argument("dir")
    p.add_argument("--format", choices=["RGB", "BGR"], default="RGB")
    p.add_argument("--mean", type=float, nargs=3, default=[0, 0, 0])
    p.add_argument("--std", type=float, nargs=3, default=[255, 255, 255])
    p.add_argument("--start")
    p.add_argument("--end", nargs="+")
    p.add_argument("--size", type=int, nargs=2)
    p.add_argument("--method", default="MinMax")
    p.set_defaults(run=prepare)
    p = commands.add_parser("wrap")
    p.add_argument("dir")
    p.add_argument("name")
    p.set_defaults(run=wrap)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
