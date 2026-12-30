"""Small source checks shared by tests of native functions and their Kotlin callers."""

import re
import unittest


# Braces in comments, log strings and character literals do not delimit a block.
_BLOCK = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[{}]""", re.DOTALL)


def _body(source: str, name: str, signature: str) -> str:
    match = re.search(signature, source)
    if not match:
        raise AssertionError(f"missing function {name}")
    depth = 1
    for token in _BLOCK.finditer(source, match.end()):
        if token[0] == "{":
            depth += 1
        elif token[0] == "}":
            depth -= 1
            if depth == 0:
                return source[match.end() : token.start()]
    raise AssertionError(f"unterminated function {name}")


def function_body(source: str, name: str) -> str:
    # Allow function pointer parameters. An earlier conditional call to the
    # same function has an extra closing parenthesis before the block.
    parameters = r"\((?:[^;{}()]|\([^;{}()]*\))*\)"
    return _body(source, name, rf"\b{re.escape(name)}\s*{parameters}\s*\{{")


def kotlin_function_body(source: str, name: str) -> str:
    return _body(source, name, rf"\bfun\s+{re.escape(name)}\s*\([^)]*\)[^={{]*\{{")


def require_order(test: unittest.TestCase, text: str, *needles: str) -> None:
    position = 0
    for needle in needles:
        found = text.find(needle, position)
        test.assertNotEqual(-1, found, f"missing ordered token: {needle}")
        position = found + len(needle)
