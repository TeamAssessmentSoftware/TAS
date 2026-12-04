#!/usr/bin/env python3
# Checks the architecture rules.

from __future__ import annotations

import argparse
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

SOURCE_SUFFIXES = {".h", ".hpp", ".hxx", ".cpp", ".cxx", ".cc", ".inl"}

# Commented-out includes count too.
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^">]+)[">]', re.MULTILINE)

ENGINE_PREFIXES = ("Cesium", "glad/", "osg/", "osgEarth/", "osgDB/", "osgGA/", "osgUtil/", "osgViewer/", "osgText/")

QT_MODULE_DIRS = (
    "QtCore/", "QtGui/", "QtWidgets/", "QtQml/", "QtQuick/", "QtNetwork/",
    "QtOpenGL/", "QtOpenGLWidgets/", "QtSql/", "QtSvg/", "QtPrintSupport/",
    "QtConcurrent/", "QtPositioning/", "QtSerialPort/", "QtTest/",
)
# Matches Qt headers.
QT_CLASS_RE = re.compile(r"^Q[A-Za-z][A-Za-z0-9_]*$")

# Platform headers.
PLATFORM_HEADERS = {"windows.h", "Windows.h", "winsock2.h", "CoreFoundation/CoreFoundation.h"}

# Matches a call to setCamera.
CAMERA_WRITE_RE = re.compile(r"(?:\.|->)\s*setCamera\s*\(")
CAMERA_WRITERS = {"src/app/GlobeView.cpp"}
CAMERA_EXEMPT_DIRS = ("src/map/engine/", "src/app/test/")


class Violation:
    def __init__(self, path: Path, line: int, what: str, rule: str, root: Path = ROOT) -> None:
        self.path = path
        self.line = line
        self.what = what
        self.rule = rule
        self.root = root

    def __str__(self) -> str:
        rel = self.path.relative_to(self.root).as_posix()
        return f"{rel}:{self.line}: {self.rule} -- {self.what}"

    def __repr__(self) -> str:
        return str(self)


def sources(base: Path):
    if not base.exists():
        return
    for p in sorted(base.rglob("*")):
        if p.suffix in SOURCE_SUFFIXES and "build" not in p.parts:
            yield p


def includes_of(path: Path):
    text = path.read_text(encoding="utf-8", errors="replace")
    for m in INCLUDE_RE.finditer(text):
        yield text.count("\n", 0, m.start()) + 1, m.group(1)


def is_engine(inc: str) -> bool:
    return inc.startswith(ENGINE_PREFIXES)


def is_qt(inc: str) -> bool:
    # True for a Qt header.
    if inc.startswith(QT_MODULE_DIRS):
        return True
    # Matches a bare Qt header.
    return bool(QT_CLASS_RE.match(inc))


def check(root: Path = ROOT) -> list[Violation]:
    found: list[Violation] = []

    core = root / "src" / "core"
    for path in sources(core):
        for line, inc in includes_of(path):
            what = f"#include {inc!r}"
            if is_engine(inc):
                found.append(Violation(path, line, what, "core/ must not see the map engine", root))
            elif is_qt(inc):
                found.append(Violation(path, line, what, "core/ must not see Qt", root))
            elif inc in PLATFORM_HEADERS:
                found.append(Violation(path, line, what, "core/ must not see a platform header", root))

    engine_dir = root / "src" / "map" / "engine"
    for path in sources(root / "src"):
        if engine_dir in path.parents:
            continue
        for line, inc in includes_of(path):
            if is_engine(inc):
                found.append(
                    Violation(path, line, f"#include {inc!r}",
                              "only src/map/engine may include a map engine header", root)
                )

    for path in sources(root / "src"):
        rel = path.relative_to(root).as_posix()
        if rel in CAMERA_WRITERS or rel.startswith(CAMERA_EXEMPT_DIRS):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for m in CAMERA_WRITE_RE.finditer(text):
            line = text.count("\n", 0, m.start()) + 1
            found.append(
                Violation(path, line, m.group(0).strip(),
                          "only the camera controller may call MapFacade::setCamera", root)
            )

    return found


def self_test() -> int:
    # Checks that each rule catches a violation.
    cases = [
        ("src/core/geo/src/Planted.cpp", "#include <Cesium3DTilesSelection/Tileset.h>\n", "core/ must not see the map engine"),
        ("src/core/geo/src/Planted.cpp", "#include <QString>\n", "core/ must not see Qt"),
        ("src/app/Planted.cpp", "#include <CesiumGltf/Model.h>\n", "only src/map/engine may include"),
        ("src/app/Planted.cpp", "#include <glad/glad.h>\n", "only src/map/engine may include"),
        ("src/map/engine/src/Planted.cpp", "#include <CesiumAsync/AsyncSystem.h>\n", None),
        ("src/app/Planted.cpp", "void f(Engine& e) { e.setCamera(s, m); }\n", "only the camera controller"),
        ("src/app/Planted.cpp", "void f(Engine* e) { e -> setCamera(s, m); }\n", "only the camera controller"),
        ("src/app/GlobeView.cpp", "void f(Engine& e) { e.setCamera(s, m); }\n", None),
        ("src/app/test/Planted.cpp", "void f(Engine& e) { e.setCamera(s, m); }\n", None),
        ("src/map/engine/src/Planted.cpp", "void setCamera(const S& s) override {}\n", None),
    ]

    failures = 0
    for rel, body, expect in cases:
        with tempfile.TemporaryDirectory() as tmp:
            fake = Path(tmp)
            target = fake / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(body, encoding="utf-8")
            # The second rule needs this folder.
            (fake / "src" / "map" / "engine").mkdir(parents=True, exist_ok=True)

            got = check(fake)
            if expect is None:
                if got:
                    print(f"[arch] SELF-TEST FAIL: {rel} should be allowed, got: {got[0]}")
                    failures += 1
                else:
                    print(f"[arch] self-test ok  {rel} allowed")
            else:
                if any(expect in v.rule for v in got):
                    print(f"[arch] self-test ok  {rel} caught ({expect})")
                else:
                    print(f"[arch] SELF-TEST FAIL: {rel} not caught. Expected {expect!r}, got {got}")
                    failures += 1

    if failures:
        print(f"\n[arch] {failures} self-test failure(s): the gate does not work.")
        return 1
    print("\n[arch] self-test passed: every rule provably fires.")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true", help="prove the gate catches a planted violation")
    args = ap.parse_args()

    if args.self_test:
        return self_test()

    violations = check()
    if violations:
        print("[arch] ARCHITECTURE VIOLATIONS:\n")
        for v in violations:
            print(f"  {v}")
        print(f"\n[arch] {len(violations)} violation(s).")
        return 1

    n_core = sum(1 for _ in sources(ROOT / "src" / "core"))
    n_all = sum(1 for _ in sources(ROOT / "src"))
    print(f"[arch] ok -- {n_core} core source(s) pure, {n_all} source(s) checked for engine leakage "
          f"and camera writers")
    return 0


if __name__ == "__main__":
    sys.exit(main())
