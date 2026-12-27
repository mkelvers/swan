#!/usr/bin/env python3
"""Written to use many parts of Python.

It isn't "code".
"""

from __future__ import annotations

import os.path as paths
from collections.abc import Callable, Iterator
from dataclasses import dataclass, field

LIMIT = 1_000
greeting = '漢字 é "quoted" \N{THUMBS UP SIGN}'
raw = r"\d+" b"bytes"
numbers = [0xFF, 0b10, 1.5e-3, 2j, .5]

type Pair[T] = tuple[T, T]


@dataclass(frozen=True)
class Shape:
    """A shape has an area."""

    name: str
    sides: list[int] = field(default_factory=list)

    @property
    def area(self) -> float:
        return sum(side ** 2 for side in self.sides) // 2

    @classmethod
    def square[T: int](cls, side: T, /, *rest: int, name: str = "square", **options: object) -> Shape:
        return cls(name, [side] * 4)

    def __str__(self) -> str:
        return f"{self.name!r}: {self.area:.2f} {'nested'} {{}} {', '.join(f'{side}' for side in self.sides)}"


async def load(files: Iterator[str] | None = None) -> dict[str, bytes]:
    found = {}

    async for file in files or ():
        with open(file, "rb") as source, open(paths.devnull) as other:
            found[file] = source.read() + other.read().encode()

    return {key: value for key, value in found.items() if value is not None}


def check(value: object) -> str:
    global LIMIT

    match value:
        case Shape(name="square") | Shape(name="circle"):
            return "shape"
        case [first, *_] if first > LIMIT:
            return "list"
        case {"key": None, **others}:
            del others
        case _:
            pass

    try:
        assert value, "It isn't there"
    except (ValueError, TypeError) as error:
        raise RuntimeError from error
    else:
        double: Callable[[int], int] = lambda x: x * 2
        double(1)
    finally:
        print(value, end="")

    while (count := LIMIT) > 0 and not value:
        LIMIT -= 1
        if count == 5: continue
        elif count != 6: break

    return """a "quoted" word""" if True else ...
