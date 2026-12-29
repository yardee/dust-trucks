"""Builds the core library, its tests and the headless hosts.

  scons [build_dir=build/<name>] [areas=base,soil,...] [mode=release|debug|asan]

An area is a folder in core/src with an optional core/tests/test_<area>.cpp. The area sim and a test
without such a folder (test_api, test_feel) work through the C interface and need the whole core.
"""
from pathlib import Path

variables = Variables()
variables.AddVariables(
    ("build_dir", "output folder, also holds its own .sconsign", ""),
    ("areas", "comma separated areas, empty for everything", ""),
    EnumVariable("mode", "build mode", "release", allowed_values=("release", "debug", "asan")),
)
env = Environment(variables=variables, tools=["clang", "clang++", "applelink", "ar"])
Help(__doc__ + variables.GenerateHelpText(env))
if variables.UnknownVariables():
    print("unknown option:", ", ".join(variables.UnknownVariables()))
    Exit(2)

root = Path(Dir("#").abspath)
source_areas = sorted(p.name for p in (root / "core/src").iterdir() if p.is_dir())
test_areas = sorted(p.stem.removeprefix("test_") for p in (root / "core/tests").glob("test_*.cpp"))

requested = sorted({a.strip() for a in env["areas"].split(",") if a.strip()})
unknown = [a for a in requested if a not in source_areas and a not in test_areas]
if unknown:
    print("unknown area:", ", ".join(unknown))
    Exit(2)

whole_core = not requested or any(a == "sim" or a not in source_areas for a in requested)
library_areas = source_areas if whole_core else requested
selected_tests = [a for a in test_areas if not requested or a in requested]

default_name = "-".join(requested) or "all"
if env["mode"] != "release":
    default_name += "-" + env["mode"]
build = Path(env["build_dir"] or f"build/{default_name}")
build_abs = (root / build).resolve()
if not GetOption("no_exec"):
    build_abs.mkdir(parents=True, exist_ok=True)
SConsignFile(str(build_abs / ".sconsign"))

mode_flags = {
    "release": ["-O2", "-g", "-DNDEBUG"],
    "debug": ["-O1", "-g"],
    "asan": ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"],
}[env["mode"]]
env.Replace(CC="clang", CXX="clang++", LINK="clang++")
# The oldest system Godot 4.8 runs on. An engine module warns when the core is built for a newer one than its own.
macos_target = "-mmacosx-version-min=13.0"
env.Append(
    CPPPATH=["#core/include", "#core/src"],
    # Contracted multiply-adds differ between build modes and would change the state hash.
    CCFLAGS=["-arch", "arm64", macos_target, "-Wall", "-ffp-contract=off"] + mode_flags,
    CXXFLAGS=["-std=c++20", "-Wextra"],
    LINKFLAGS=["-arch", "arm64", macos_target] + [f for f in mode_flags if f.startswith("-fsanitize")],
)


def compile_file(environment, source):
    relative = source.relative_to(root)
    return environment.Object(str(build / "obj" / relative.with_suffix(".o")), str(relative))


core_sources = [f for a in library_areas for f in sorted((root / "core/src" / a).glob("*.cpp"))]
library = []
if core_sources:
    library = env.StaticLibrary(str(build / "libdt_core.a"), [compile_file(env, f) for f in core_sources])

test_env = env.Clone()
test_env.Append(CPPDEFINES=[
    ("DT_DATA_DIR", f'\\"{root / "data"}\\"'),
    ("DT_BUILD_DIR", f'\\"{build_abs}\\"'),
])
c_env = env.Clone()
c_env.Append(CFLAGS=["-std=c11", "-Werror"])

programs, tests = [library], []


def program(environment, folder, source):
    target = environment.Program(str(build / folder / source.stem), [compile_file(environment, source), library])
    programs.append(target)
    return target


for area in selected_tests:
    program(test_env, "tests", root / "core/tests" / f"test_{area}.cpp")
    tests.append(f"test_{area}")

if "sim" in library_areas:
    # C hosts are conformance checks and run with the tests, C++ hosts are tools.
    for source in sorted((root / "hosts/headless").glob("*.c")):
        program(c_env, "tests", source)
        tests.append(source.stem)
    for source in sorted((root / "hosts/headless").glob("*.cpp")):
        program(env, "bin", source)

if not GetOption("no_exec") and not GetOption("clean"):
    (build_abs / "tests.txt").write_text("".join(f"{t}\n" for t in tests))

Default(programs)
