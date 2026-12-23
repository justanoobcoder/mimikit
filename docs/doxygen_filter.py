"""Doxygen's input filter for the public headers, which are commented for people.

Doxygen only reads special comments, so this turns the plain ones into those: `//` above a
declaration into `///`, `//` after one into `///<`, and the examples, which are indented by three
spaces or more, into @code blocks. A comment that is followed by a blank line describes the file.
Usage: doxygen_filter.py HEADER
"""

import re
import sys

COMMENT = re.compile(r"(\s*)//(.*)")
TRAILING = re.compile(r"(.*[;,{})]\s*)// (.*)")
EXAMPLE = re.compile(r" {3,}\S")


def convert_block(block, describes_file):
    """Returns the Doxygen comment for the lines of one comment, given as (indent, text)."""
    indent = block[0][0]
    lines = ["@file"] if describes_file else []
    in_example = False
    for _, text in block:
        if in_example != bool(EXAMPLE.match(text)):
            lines.append("@endcode" if in_example else "@code{.cpp}")
            in_example = not in_example
        lines.append(text if in_example else text.replace("\\", "\\\\"))
    if in_example:
        lines.append("@endcode")
    return [f"{indent}/// {line.removeprefix(' ')}".rstrip() for line in lines]


def convert(source):
    result = []
    block = []
    trailing_column = None  # Of the // after the declaration above, which may go on below it.
    for line in source:
        comment = COMMENT.fullmatch(line)
        if comment and trailing_column == len(comment[1]):
            result.append(f"{comment[1]}///<{comment[2]}")
            continue
        trailing_column = None
        if comment:
            block.append(comment.groups())
            continue
        if block:
            result += convert_block(block, describes_file=not line)
            block = []
        trailing = TRAILING.fullmatch(line)
        if trailing and trailing[2].startswith(("NOLINT", "namespace ")):
            line = trailing[1].rstrip()
        elif trailing:
            trailing_column = len(trailing[1])
            line = f"{trailing[1]}///< {trailing[2]}"
        result.append(line)
    return result


def main():
    with open(sys.argv[1], encoding="utf-8") as header:
        print("\n".join(convert(header.read().splitlines())))


main()
