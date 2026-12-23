#!/usr/bin/env python3
"""epcontext.py — Says whether an ONNX model has a node EPContext, from its graph.

Usage: epcontext.py [--source NAME] MODEL.onnx

Exit status 0: a node of the model, or of a graph inside a node, has the operator EPContext
of the domain com.microsoft; with --source, its attribute source is also NAME. That is what
the execution provider asks of a node that it takes (IsOurs in ep.cc). 1: no node is like
that. 2: the file is not an ONNX model.

It reads the file as protobuf by itself and needs no package. Only nodes count: the same
words elsewhere in the file, in a description for example, do not. What is not a node is
skipped, so a large model takes no longer.
"""
import mmap
import sys

# The numbers of the fields in onnx.proto
MODEL_GRAPH = 7
GRAPH_NODE = 1
NODE_OP_TYPE, NODE_ATTRIBUTE, NODE_DOMAIN = 4, 5, 7
ATTRIBUTE_NAME, ATTRIBUTE_S, ATTRIBUTE_G, ATTRIBUTE_GRAPHS = 1, 4, 6, 11


def number_at(data, start, end):
    """The number (a varint) at data[start], and where the next thing starts."""
    value = shift = 0
    while True:
        if start >= end or shift > 63:
            raise ValueError("it is not protobuf")
        byte = data[start]
        start += 1
        value |= (byte & 0x7F) << shift
        if byte < 0x80:
            return value, start
        shift += 7


def fields(data, start, end):
    """The fields of the message in data[start:end]: the number of each, and for bytes or a
    message where it starts and ends (else None)."""
    while start < end:
        key, start = number_at(data, start, end)
        kind = key & 7
        where = None
        if kind == 0:       # a number
            _, start = number_at(data, start, end)
        elif kind == 1:     # 64 bits
            start += 8
        elif kind == 5:     # 32 bits
            start += 4
        elif kind == 2:     # bytes or a message, after their length
            size, start = number_at(data, start, end)
            where = (start, start + size)
            start += size
        else:
            raise ValueError("it is not protobuf")
        if start > end:
            raise ValueError("it is not protobuf")
        yield key >> 3, where


def in_graph(data, graph, source):
    """Whether a node of the graph at `graph`, or of a graph inside one, is what is asked for."""
    return any(number == GRAPH_NODE and where and is_node(data, where, source)
               for number, where in fields(data, *graph))


def is_node(data, node, source):
    op_type = domain = b""
    sources, graphs = [], []
    for number, where in fields(data, *node):
        if where is None:
            continue
        if number == NODE_OP_TYPE:
            op_type = data[where[0]:where[1]]
        elif number == NODE_DOMAIN:
            domain = data[where[0]:where[1]]
        elif number == NODE_ATTRIBUTE:
            name = text = None
            for inner, part in fields(data, *where):
                if part is None:
                    continue
                if inner == ATTRIBUTE_NAME:
                    name = data[part[0]:part[1]]
                elif inner == ATTRIBUTE_S:
                    text = data[part[0]:part[1]]
                elif inner in (ATTRIBUTE_G, ATTRIBUTE_GRAPHS):
                    graphs.append(part)
            if name == b"source":
                sources.append(text)
    if op_type == b"EPContext" and domain == b"com.microsoft" \
            and (source is None or source.encode() in sources):
        return True
    return any(in_graph(data, graph, source) for graph in graphs)


def main():
    args = sys.argv[1:]
    source = None
    if len(args) == 3 and args[0] == "--source":
        source, args = args[1], args[2:]
    if len(args) != 1 or args[0].startswith("-"):
        sys.exit(__doc__)
    try:
        with open(args[0], "rb") as file, \
                mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as data:
            graphs = [where for number, where in fields(data, 0, len(data))
                      if number == MODEL_GRAPH and where]
            if not graphs:
                raise ValueError("it has no graph")
            found = any(in_graph(data, graph, source) for graph in graphs)
    except (OSError, ValueError) as error:
        print(f"{args[0]} is not an ONNX model: {error}", file=sys.stderr)
        sys.exit(2)
    sys.exit(0 if found else 1)


if __name__ == "__main__":
    main()
