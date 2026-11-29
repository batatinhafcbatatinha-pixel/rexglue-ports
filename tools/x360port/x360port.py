#!/usr/bin/env python3
"""x360port: build a native PC port of any Xbox 360 game from its disc files, with the same steps for every game.

usage: python tools/x360port/x360port.py <step> [--port DIR] [--jobs N] [--force]

The generic path of this repository: no game-specific code, only the ReXGlue SDK's own project template (rexglue init)
and its runtime, Xenos GPU emulation included (the ports in games/ replace that with native renderers; a generic port
keeps it). A port folder holds game_files/ (the disc, copied and checked by the launcher). Generated files go to
<port>/project (the ReXGlue project) and <port>/build. Steps (each skips itself when done; --force redoes it):
  sdk        the pinned ReXGlue SDK (tools/x360port/sdk.json), once for the repository (.local/sdk)
  sdkvk      Windows, optional (long): the same SDK built from source with its Vulkan renderer too
             (.local/sdk/<folder>-vulkan); games built afterwards can run on Vulkan (pc-settings.ini api = vulkan)
  msvcsdk    Windows: the MSVC C/C++ runtime and the Windows SDK the SDK's libraries were built against, fetched
             with xwin (pinned, SHA-256 checked) into .local/xwin, so LLVM (clang + lld) builds without Visual Studio
  learn      functions a run called that the analysis did not find (the runtime's "[FATAL] Call to invalid or
             unregistered function" in build/logs) are declared in the manifest: the next build includes them
  init       rexglue init: the project and manifest for the game's default.xex
  codegen    rexglue codegen: the game's PowerPC code as C++
  prepare    sdk msvcsdk init learn codegen
  compile    compile and link build/game.exe
  play       run the game
"""
import argparse
import hashlib
import json
import re
import os
import shutil
import subprocess
import sys
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
LOCAL = REPO / '.local'
PIN = json.loads((HERE / 'sdk.json').read_text(encoding='utf-8'))
SDK = PIN['sdk']
if sys.platform == 'darwin':
    SDK = {**SDK, **PIN['sdk_mac']}
elif os.name != 'nt':
    SDK = {**SDK, **PIN['sdk_linux']}
EXE = '.exe' if os.name == 'nt' else ''
XWIN_VERSION = '0.10.0'
XWIN_URL = (f'https://github.com/Jake-Shadle/xwin/releases/download/{XWIN_VERSION}/'
            f'xwin-{XWIN_VERSION}-x86_64-pc-windows-msvc.tar.gz')
XWIN_SHA256 = '96e83665ef5c1406aabd0be603a8d08e67e604f36fda630b6807ee948a614e26'
XWIN = LOCAL / 'xwin'
# What a build needs from xwin's output; its last step (a convenience symlink) fails without the Windows
# symlink privilege, which these files do not depend on.
XWIN_NEEDED = ('crt/include/vcruntime.h', 'crt/lib/x86_64/msvcrt.lib', 'sdk/include/um/windows.h',
               'sdk/include/ucrt/stdio.h', 'sdk/lib/um/x86_64/kernel32.lib', 'sdk/lib/ucrt/x86_64/ucrt.lib')
NAME = 'game'   # the CMake target and executable of every generic port


class Port:
    def __init__(self, folder):
        self.dir = Path(folder).resolve()
        self.files = self.dir / 'game_files'
        self.project = self.dir / 'project'
        self.build = self.dir / 'build'
        self.manifest = self.project / f'{NAME}_manifest.toml'
        self.stamp = self.dir / 'build' / 'codegen-complete.json'
        self.exe = self.build / (NAME + EXE)


def parallel_args(jobs):
    """The jobs option of a build command.

    Under the launcher's worker monitor (PORT_WORKERS_AUTO=1 and a jobserver in MAKEFLAGS; port-installer's
    setup/port_workers.py) there is none: Ninja takes its jobs from the jobserver, which the monitor moves with the
    free RAM and the CPU. Otherwise it is the number given."""
    if os.environ.get('PORT_WORKERS_AUTO') == '1' and 'jobserver-auth' in os.environ.get('MAKEFLAGS', ''):
        return []
    return ['--parallel', str(jobs)]


def env_jobs():
    """PORT_JOBS: the number of jobs the launcher's setup chose (0 when it is not set)."""
    try:
        return max(0, int(os.environ.get('PORT_JOBS', '0')))
    except ValueError:
        return 0


def log(msg):
    print(msg, flush=True)


def run(cmd, cwd=None):
    log('$ ' + ' '.join(str(c) for c in cmd))
    r = subprocess.run([str(c) for c in cmd], cwd=cwd)
    if r.returncode != 0:
        raise SystemExit(f'failed ({r.returncode}): {Path(str(cmd[0])).name}')


def need(name):
    path = shutil.which(name)
    if not path:
        raise SystemExit(f'{name} was not found: run this through the launcher or Setup (they put the build tools in PATH)')
    return path


def sdk_prefix():
    return LOCAL / 'sdk' / SDK['folder']


def vulkan_sdk_prefix():
    """The SDK built from source with Vulkan (sdkvk), or None when it has not been built."""
    prefix = LOCAL / 'sdk' / (SDK['folder'] + '-vulkan')
    return prefix if (prefix / 'vulkan-sdk.txt').is_file() else None


def build_prefix():
    """The SDK a game links against: the one with Vulkan when it is there (it also has Direct3D 12)."""
    return vulkan_sdk_prefix() or sdk_prefix()


def step_sdkvk(port, args):
    """The pinned SDK built from source with -DREXGLUE_USE_VULKAN=ON (the Windows release ships Direct3D 12 only),
    with the port patches and a gpu_backend option, installed next to the downloaded one."""
    if os.name != 'nt':
        raise SystemExit('sdkvk is for Windows (the Linux and macOS SDKs already have Vulkan)')
    source = PIN['sdk_source']
    prefix = LOCAL / 'sdk' / (SDK['folder'] + '-vulkan')
    if (prefix / 'vulkan-sdk.txt').is_file() and not args.force:
        log('- ReXGlue SDK with Vulkan: ' + str(prefix))
        return
    need('git'), need('cmake'), need('ninja')
    clang, clangxx = need('clang' + EXE), need('clang++' + EXE)
    step_msvcsdk(port, args)
    os.environ.update(xwin_env())
    tree = LOCAL / 'sdk-src' / 'sdk'
    if not (tree / '.git').is_dir():
        tree.mkdir(parents=True, exist_ok=True)
        run(['git', 'init', '-q', tree])
        run(['git', '-C', tree, 'remote', 'add', 'origin', source['repo']])
    run(['git', '-C', tree, 'fetch', '-q', '--depth', '1', 'origin', source['commit']])
    run(['git', '-C', tree, 'checkout', '-q', '-f', source['commit']])
    run(['git', '-C', tree, 'submodule', 'update', '-q', '--init', '--recursive', '--depth', '1', '--jobs', '4'])
    # Git without symlink rights writes a symlink as a text file holding its target: put the target there.
    links = subprocess.run(['git', '-C', str(tree), 'submodule', 'foreach', '--recursive', '--quiet',
                            'git ls-files -s | grep "^120000" | cut -f2 | sed "s|^|$displaypath/|" || true'],
                           capture_output=True, text=True).stdout.split()
    for rel in links:
        f = tree / rel
        if f.is_file() and f.stat().st_size < 512:
            target = (f.parent / f.read_text(encoding='utf-8', errors='replace').strip()).resolve()
            if target.is_file():
                shutil.copyfile(target, f)
            elif target.is_dir():
                f.unlink()
                shutil.copytree(target, f)
    for patch in SDK.get('patches', []) + source.get('patches', []):
        f = tree / patch['file']
        text = f.read_text(encoding='utf-8')
        if patch['new'] not in text:
            if patch['old'] not in text:
                raise SystemExit(f'Unexpected SDK source: cannot apply {patch["name"]} to {f}')
            f.write_text(text.replace(patch['old'], patch['new'], 1), encoding='utf-8')
    build = LOCAL / 'sdk-src' / 'build'
    run(['cmake', '-S', tree, '-B', build, '-G', 'Ninja Multi-Config', '-DCMAKE_C_COMPILER=' + clang,
         '-DCMAKE_CXX_COMPILER=' + clangxx, '-DCMAKE_C_FLAGS=-march=x86-64-v2', '-DCMAKE_CXX_FLAGS=-march=x86-64-v2',
         '-DCMAKE_CXX_STANDARD=23', '-DCMAKE_CONFIGURATION_TYPES=RelWithDebInfo',
         '-DCMAKE_TRY_COMPILE_CONFIGURATION=Release', '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL',
         '-DREXGLUE_USE_VULKAN=ON', '-DREXGLUE_USE_D3D12=ON'])
    run(['cmake', '--build', build, '--config', 'RelWithDebInfo', *parallel_args(args.jobs)])
    run(['cmake', '--install', build, '--config', 'RelWithDebInfo', '--prefix', prefix])
    # The codegen tool ships in Release only and does not depend on the renderer: the downloaded SDK's (same commit).
    step_sdk(port, args)
    for name in ('rexglue' + EXE, 'rexruntime.dll', 'TracyClient.dll'):   # the tool and the Release DLLs it loads
        if (sdk_prefix() / 'bin' / name).is_file():
            shutil.copy2(sdk_prefix() / 'bin' / name, prefix / 'bin' / name)
    (prefix / 'lib/cmake/rexglue/rexglueTargets-release.cmake').write_text(
        '# x360port sdkvk: the codegen tool, copied from the downloaded SDK (the same commit)\n'
        'set_property(TARGET rex::rexglue APPEND PROPERTY IMPORTED_CONFIGURATIONS RELEASE)\n'
        'set_target_properties(rex::rexglue PROPERTIES IMPORTED_LOCATION_RELEASE "${_IMPORT_PREFIX}/bin/rexglue.exe")\n'
        'list(APPEND _cmake_import_check_targets rex::rexglue)\n'
        'list(APPEND _cmake_import_check_files_for_rex::rexglue "${_IMPORT_PREFIX}/bin/rexglue.exe")\n',
        encoding='utf-8')
    # The SDK's install registers its prefix in the CMake user package registry; take that entry out again, so
    # other projects keep finding what they found before.
    import hashlib as _hashlib
    key = _hashlib.md5(prefix.as_posix().lower().encode()).hexdigest()   # as CMake spells the prefix
    subprocess.run(['reg', 'delete', r'HKCU\Software\Kitware\CMake\Packages\rexglue', '/v', key, '/f'],
                   capture_output=True)
    (prefix / 'vulkan-sdk.txt').write_text(f'{source["repo"]} {source["commit"]} Vulkan + Direct3D 12\n',
                                           encoding='utf-8')
    log('- ReXGlue SDK with Vulkan: ' + str(prefix))


def step_sdk(port, args):
    prefix = sdk_prefix()
    if not (prefix / 'lib/cmake/rexglue').is_dir() or args.force:
        archive = LOCAL / 'downloads' / Path(SDK['url']).name
        if not archive.is_file():
            log('Downloading the ReXGlue SDK ' + SDK['version'])
            archive.parent.mkdir(parents=True, exist_ok=True)
            try:
                with urllib.request.urlopen(urllib.request.Request(SDK['url'], headers={'User-Agent': 'x360port'}), timeout=600) as r:
                    archive.write_bytes(r.read())
            except urllib.error.HTTPError as error:
                raise SystemExit(f"{SDK['url']}: HTTP {error.code}. The SDK pinned in {HERE / 'sdk.json'} is no longer "
                                 'available; update its url and sha256 (python tools/check_pins.py checks every pin)')
        if hashlib.sha256(archive.read_bytes()).hexdigest() != SDK['sha256']:
            archive.unlink()
            raise SystemExit('ReXGlue SDK download damaged or changed (SHA-256 mismatch); run Setup again')
        with zipfile.ZipFile(archive) as z:
            z.extractall(LOCAL / 'sdk')
    if not (prefix / 'lib/cmake/rexglue').is_dir():
        raise SystemExit(f'{prefix} is not a ReXGlue SDK install (lib/cmake/rexglue missing)')
    if os.name != 'nt':
        tool = prefix / 'bin/rexglue'
        if tool.is_file():
            tool.chmod(tool.stat().st_mode | 0o111)
    # The same header patches as the ports (keep host floating-point exceptions masked when the guest writes FPSCR).
    for patch in SDK.get('patches', []):
        header = prefix / patch['file']
        text = header.read_text(encoding='utf-8')
        if patch['new'] not in text:
            if patch['old'] not in text:
                raise SystemExit(f'Unexpected SDK version: cannot apply {patch["name"]} to {header}')
            header.write_text(text.replace(patch['old'], patch['new'], 1), encoding='utf-8')
            log('Applied SDK patch ' + patch['name'])
    log('- ReXGlue SDK: ' + str(prefix))


def msvc_env_present():
    """A Visual Studio developer environment (vcvars) is already loaded."""
    return any((Path(d) / 'vcruntime.h').is_file() for d in os.environ.get('INCLUDE', '').split(';') if d)


def step_msvcsdk(port, args):
    if os.name != 'nt' or msvc_env_present():
        return
    if all((XWIN / f).is_file() for f in XWIN_NEEDED) and not args.force:
        log('- MSVC runtime and Windows SDK (xwin): already fetched')
        return
    import tarfile
    work = LOCAL / 'xwin-dl'
    exe = next(work.glob('*/xwin.exe'), None) if work.is_dir() else None
    if not exe:
        log(f'Downloading xwin {XWIN_VERSION} (fetches the MSVC runtime and Windows SDK from Microsoft)')
        work.mkdir(parents=True, exist_ok=True)
        archive = work / 'xwin.tar.gz'
        with urllib.request.urlopen(urllib.request.Request(XWIN_URL, headers={'User-Agent': 'x360port'}), timeout=300) as r:
            archive.write_bytes(r.read())
        if hashlib.sha256(archive.read_bytes()).hexdigest() != XWIN_SHA256:
            archive.unlink()
            raise SystemExit('xwin download damaged or changed (SHA-256 mismatch); run Setup again')
        with tarfile.open(archive) as t:
            t.extractall(work)
        exe = next(work.glob('*/xwin.exe'))
    # Accepting the license here is what installing the Visual Studio Build Tools would ask for: the same files.
    subprocess.run([str(exe), '--accept-license', '--arch', 'x86_64', '--cache-dir', str(LOCAL / 'xwin-cache'),
                    'splat', '--disable-symlinks', '--output', str(XWIN)])
    missing = [f for f in XWIN_NEEDED if not (XWIN / f).is_file()]
    if missing:
        raise SystemExit('xwin did not produce ' + ', '.join(missing))
    log('- MSVC runtime and Windows SDK: ' + str(XWIN))


def xwin_env():
    """INCLUDE / LIB for clang and lld over the xwin output (what vcvars would set)."""
    inc = ['crt/include', 'sdk/include/ucrt', 'sdk/include/um', 'sdk/include/shared', 'sdk/include/winrt',
           'sdk/include/cppwinrt']
    lib = ['crt/lib/x86_64', 'sdk/lib/um/x86_64', 'sdk/lib/ucrt/x86_64']
    return {'INCLUDE': ';'.join(str(XWIN / d) for d in inc), 'LIB': ';'.join(str(XWIN / d) for d in lib)}


def rexglue():
    return sdk_prefix() / 'bin' / ('rexglue' + EXE)


def step_init(port, args):
    if port.manifest.is_file() and not args.force:
        log('- ReXGlue project: already created')
        return
    xex = port.files / 'default.xex'
    if not xex.is_file():
        raise SystemExit(f'{xex} is missing: install the game files first (the launcher does it from your disc)')
    if port.project.exists():
        shutil.rmtree(port.project)
    run([rexglue(), '-f', 'init', '--project-name', NAME, '--xex-path', xex, '--game-root', port.files,
         '--project-root', port.project, '--scan-dll'], cwd=port.dir)
    generic_project(port)


RUNTIME_MISSING = re.compile(r'Call to invalid or unregistered function at guest address (0x[0-9A-Fa-f]{8})')
UNRESOLVED = re.compile(r'^\s*(0x[0-9A-Fa-f]{8}) from 0x[0-9A-Fa-f]+: .*target not in any function', re.M)


def declare_functions(manifest, addresses, note=None):
    """Adds entry points to [entrypoint.functions] of the manifest (rexglue finds their end itself). note: a trailing
    comment on each line, so a later pass can tell its own lines apart (the scan's)."""
    text = manifest.read_text(encoding='utf-8')
    have = set(a.lower() for a in re.findall(r'^(0x[0-9A-Fa-f]+)\s*=', text, re.M))
    new = []
    for a in addresses:
        if a.lower() not in have:
            have.add(a.lower())
            new.append('0x' + a[2:].upper())
    if not new:
        return 0
    tail = f'  # {note}' if note else ''
    lines = ''.join(f'{a} = {{}}{tail}\n' for a in new)
    if '[entrypoint.functions]' in text:
        text = text.replace('[entrypoint.functions]\n', '[entrypoint.functions]\n' + lines, 1)
    else:
        text = text.rstrip('\n') + '\n\n[entrypoint.functions]\n# Entry points the analysis missed: branch targets outside every function and calls a run reported (x360port)\n' + lines
    manifest.write_text(text, encoding='utf-8')
    return len(new)


# The fallback emulator's CPU: Unicorn's own Windows build (the PyPI wheel carries unicorn.dll and its headers),
# pinned by hash.
UNICORN = ('2.1.1', 'unicorn-2.1.1-py2.py3-none-win_amd64.whl',
           'f0ebcfaba67ef0ebcd05ee3560268f1c6f683bdd08ff496888741a163d29735d')


def unicorn_dir():
    """Unicorn for the fallback emulator (.local/unicorn), fetched once; None when unavailable."""
    dest = LOCAL / 'unicorn'
    if (dest / 'lib/unicorn.dll').is_file():
        return dest
    if os.name != 'nt':
        return None
    version, wheel_name, sha = UNICORN
    tmp = LOCAL / 'unicorn-wheel'
    shutil.rmtree(tmp, ignore_errors=True)
    r = subprocess.run([sys.executable, '-m', 'pip', 'download', f'unicorn=={version}', '--no-deps', '--only-binary=:all:',
                        '--platform', 'win_amd64', '-d', str(tmp), '-q'], capture_output=True, text=True)
    wheel = tmp / wheel_name
    if r.returncode or not wheel.is_file() or hashlib.sha256(wheel.read_bytes()).hexdigest() != sha:
        log('- Unicorn (fallback emulator): not available, untranslated code stops the game as before')
        return None
    with zipfile.ZipFile(wheel) as z:
        for name in z.namelist():
            if name.startswith(('unicorn/include/', 'unicorn/lib/')) and not name.endswith('/'):
                target = dest / name[len('unicorn/'):]
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(z.read(name))
    shutil.rmtree(tmp, ignore_errors=True)
    return dest


def generic_project(port):
    """What rexglue init leaves out for a playable generic port: the SDK's Xenos GPU emulation (staged next to the
    executable and selected unless the command line chooses another) and x360port_host.cpp (low guest memory reads).
    Idempotent: run after init and before every compile."""
    src = port.project / 'src'
    shutil.copyfile(HERE / 'x360port_host.cpp', src / 'x360port_host.cpp')
    # The build runs codegen again (generated/rexglue.cmake, written by init): with the same jump-table limit as
    # run_codegen, or it regenerates the cut tables.
    boiler = port.project / 'generated/rexglue.cmake'
    if boiler.is_file():
        text = boiler.read_text(encoding='utf-8')
        plain = 'COMMAND $<TARGET_FILE:rex::rexglue> codegen '
        if plain in text:
            boiler.write_text(text.replace(plain, 'COMMAND $<TARGET_FILE:rex::rexglue> --max_jump_table_entries=4096 codegen '),
                              encoding='utf-8')
    cm = port.project / 'CMakeLists.txt'
    text = cm.read_text(encoding='utf-8')
    if 'src/x360port_host.cpp' not in text:
        text = text.replace('    src/main.cpp\n', '    src/main.cpp\n    src/x360port_host.cpp\n', 1)
    text = text.replace(f'rexglue_setup_target({NAME})\n', f'rexglue_setup_target({NAME} GPU_PLUGINS xenos)\n')
    cm.write_text(text, encoding='utf-8')
    app = src / f'{NAME}_app.h'
    text = app.read_text(encoding='utf-8')
    block = (
        '  // x360port begin' + '\n'
        '  // The SDK Xenos GPU emulation unless --gpu_plugin names another.' + '\n'
        '  void OnPreSetup(rex::RuntimeConfig& config) override {' + '\n'
        '    if (config.gpu_plugin.empty()) config.gpu_plugin = "xenos";' + '\n'
        '  }' + '\n'
        '  // x360port scan: X360PORT_DUMP_IMAGE=<file> writes the loaded image and exits.' + '\n'
        '  // Otherwise the fallback emulator for untranslated code (x360port_host.cpp) gets the image layout.' + '\n'
        '  void OnPostLoadXexImage() override {' + '\n'
        '    x360port_fallback_init(runtime()->virtual_membase(), PPCImageConfig.image_base,' + '\n'
        '                           PPCImageConfig.image_size, PPCImageConfig.code_base, PPCImageConfig.code_size);' + '\n'
        '    if (const char* path = std::getenv("X360PORT_DUMP_IMAGE")) {' + '\n'
        '      if (FILE* f = std::fopen(path, "wb")) {' + '\n'
        '        const uint32_t head[4] = {PPCImageConfig.image_base, PPCImageConfig.image_size,' + '\n'
        '                                  PPCImageConfig.code_base, PPCImageConfig.code_size};' + '\n'
        '        std::fwrite(head, sizeof head, 1, f);' + '\n'
        '        std::fwrite(runtime()->virtual_membase() + PPCImageConfig.image_base, 1,' + '\n'
        '                    PPCImageConfig.image_size, f);' + '\n'
        '        std::fclose(f);' + '\n'
        '      }' + '\n'
        '      std::exit(0);' + '\n'
        '    }' + '\n'
        '  }' + '\n'
        '  // x360port end' + '\n'
    )
    begin, end = '  // x360port begin\n', '  // x360port end\n'
    if begin in text:
        i = text.index(begin)
        j = text.index(end) + len(end)
        text = text[:i] + block + text[j:]
    else:
        old_patch = ('  // x360port: the SDK Xenos GPU emulation unless --gpu_plugin names another.\n'
                     '  void OnPreSetup(rex::RuntimeConfig& config) override {\n'
                     '    if (config.gpu_plugin.empty()) config.gpu_plugin = "xenos";\n'
                     '  }\n')
        hook = '  // void OnPreSetup(rex::RuntimeConfig& config) override {}\n'
        if old_patch in text:
            text = text.replace(old_patch, block, 1)
        elif hook in text:
            text = text.replace(hook, block, 1)
        else:
            raise SystemExit('unexpected rexglue init app header: ' + str(app))
        text = text.replace('  // void OnPostLoadXexImage() override {}\n', '', 1)
    if '#include <cstdio>' not in text:
        text = text.replace('#include <rex/rex_app.h>\n', '#include <rex/rex_app.h>\n#include <cstdio>\n#include <cstdlib>\n', 1)
    decl = ('void x360port_fallback_init(uint8_t* membase, uint32_t image_base, uint32_t image_size,'
            ' uint32_t code_base, uint32_t code_size);  // x360port_host.cpp\n')
    if decl not in text:
        text = text.replace('#include <cstdlib>\n', '#include <cstdlib>\n' + decl, 1)
    app.write_text(text, encoding='utf-8')
    # The fallback emulator: Unicorn's headers for x360port_host.cpp, unicorn.dll next to the game (loaded at run
    # time). Without Unicorn the port builds as before, and stops at untranslated code as before.
    uc = unicorn_dir()
    text = cm.read_text(encoding='utf-8')
    mark = '# x360port fallback\n'
    if mark in text:
        text = text[:text.index(mark)]
    # SDL's controller database next to the game, for input_options (port_input.cmake, shared with the others).
    if '# x360port controllers' not in text:
        text += ('# x360port controllers\n'
                 f'include("{(REPO / "third_party/port_input/port_input.cmake").as_posix()}")\n'
                 f'port_input_stage({NAME})\n')
    if uc:
        text += (mark +
                 f'target_compile_definitions({NAME} PRIVATE X360PORT_FALLBACK)\n'
                 f'target_include_directories({NAME} PRIVATE "{(uc / "include").as_posix()}")\n'
                 f'add_custom_command(TARGET {NAME} POST_BUILD COMMAND ${{CMAKE_COMMAND}} -E copy_if_different\n'
                 f'  "{(uc / "lib/unicorn.dll").as_posix()}" "$<TARGET_FILE_DIR:{NAME}>")\n')
    cm.write_text(text, encoding='utf-8')
    if 'src/x360port_host.cpp' not in cm.read_text(encoding='utf-8') or 'GPU_PLUGINS xenos' not in cm.read_text(encoding='utf-8'):
        raise SystemExit('unexpected rexglue init project layout: ' + str(cm))


def step_learn(port, args):
    logs = sorted((port.build / 'logs').glob('*.log')) if (port.build / 'logs').is_dir() else []
    found = []
    for f in logs:
        found += RUNTIME_MISSING.findall(f.read_text(encoding='utf-8', errors='replace'))
    if not found or not port.manifest.is_file():
        log('- functions found missing by a run: nothing new')
        return
    added = declare_functions(port.manifest, found)
    if added:
        port.stamp.unlink(missing_ok=True)       # the translation runs again with them
        log(f'{added} function(s) a run found missing declared in {port.manifest.name}')
    else:
        log('- functions found missing by a run: all declared already')


def step_codegen(port, args):
    if port.stamp.is_file() and not args.force:
        # Code translated before this check existed can still hold functions cut short: they do not compile.
        ends = function_ends_to_extend(port)
        if not ends:
            log('- translated code: already done')
            return
        set_function_ends(port.manifest, ends)
    port.stamp.unlink(missing_ok=True)
    run_codegen(port)
    # Functions the analysis ended at a blr in their middle, with branches of their own past it: their real end
    # (the next function), and the translation once more.
    for _ in range(3):
        ends = function_ends_to_extend(port)
        if not ends:
            break
        log(f'{len(ends)} function(s) ended before their own branches; extended, translating again')
        set_function_ends(port.manifest, ends)
        run_codegen(port)
    port.build.mkdir(parents=True, exist_ok=True)
    xex = port.files / 'default.xex'
    port.stamp.write_text(json.dumps({'default.xex': hashlib.sha256(xex.read_bytes()).hexdigest()}) + '\n', encoding='utf-8')


def run_codegen(port):
    # Branch targets outside every function stop the analysis ("UnresolvedCall"): they are declared as functions
    # and the translation runs again, until it passes or stops finding new ones.
    for attempt in range(8):
        # Jump tables longer than the analysis' default 512 entries (Skate 3 switches 643 ways): a cut table traps
        # at run time on the first index past the cut; the title's own bound check keeps a longer read harmless.
        cmd = [str(rexglue()), '--max_jump_table_entries=4096', 'codegen', str(port.manifest)]
        log('$ ' + ' '.join(cmd))
        proc = subprocess.Popen(cmd, cwd=port.project, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, encoding='utf-8', errors='replace')
        output = []
        for line in proc.stdout:
            print(line, end='', flush=True)
            output.append(line)
        if proc.wait() == 0:
            break
        added = declare_functions(port.manifest, UNRESOLVED.findall(''.join(output)))
        if not added:
            raise SystemExit(f'failed ({proc.returncode}): rexglue codegen')
        log(f'{added} branch target(s) declared as functions in {port.manifest.name}; translating again')
    else:
        raise SystemExit('rexglue codegen kept finding new targets; see the log')


def step_prepare(port, args):
    for step in (step_sdk, step_msvcsdk, step_init, step_learn, step_codegen):
        step(port, args)


def step_compile(port, args):
    clang, clangxx = need('clang' + EXE), need('clang++' + EXE)
    if os.name != 'nt':
        clang = shutil.which('clang-20') or clang
        clangxx = shutil.which('clang++-20') or clangxx
    need('cmake'), need('ninja')
    # pc-settings.ini api = vulkan: the runtime's own Vulkan renderer needs the SDK built with it (once, long).
    if os.name == 'nt' and vulkan_sdk_prefix() is None:
        import configparser
        cfg = configparser.ConfigParser(inline_comment_prefixes=(';', '#'))
        try:
            cfg.read(port.dir / 'pc-settings.ini', encoding='utf-8')
        except configparser.Error:
            pass
        if cfg.get('video', 'api', fallback='native').strip().lower() == 'vulkan':
            log('Vulkan chosen: building the SDK with its Vulkan renderer (once; this takes a while)')
            step_sdkvk(port, args)
    generic_project(port)
    extra = []
    if os.name == 'nt' and not msvc_env_present():
        # LLVM alone: clang for the MSVC target with lld, over the MSVC runtime and Windows SDK from xwin.
        step_msvcsdk(port, args)
        os.environ.update(xwin_env())
        extra = ['-DCMAKE_LINKER_TYPE=LLD', '-DCMAKE_RC_COMPILER=llvm-rc',
                 '-DCMAKE_TRY_COMPILE_CONFIGURATION=Release']   # xwin brings the release runtime only
    run(['cmake', '-S', port.project, '-B', port.build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=RelWithDebInfo',
         '-DCMAKE_C_COMPILER=' + clang, '-DCMAKE_CXX_COMPILER=' + clangxx, *extra,
         '-DCMAKE_PREFIX_PATH=' + build_prefix().as_posix(),
         '-Drexglue_DIR=' + (build_prefix() / 'lib/cmake/rexglue').as_posix(),
         '-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=' + port.build.as_posix()])
    # Which SDK this build links (play passes the Vulkan choice only to a runtime that has it).
    (port.build / 'sdk-prefix.txt').write_text(str(build_prefix()) + '\n', encoding='utf-8')
    run(['cmake', '--build', port.build, *parallel_args(args.jobs), '--target', NAME])
    step_scan(port, args)


def step_scan(port, args):
    """Once per port, after the first build: the entry points scan.py finds in the loaded image are declared, and the
    game is translated and built again with them (one pass instead of one run per missing function)."""
    done = port.build / 'scan-done.json'
    if done.is_file() and not args.force:
        return
    sys.path.insert(0, str(HERE))
    import scan as scanner
    image = port.build / 'image.bin'
    image.unlink(missing_ok=True)
    log('Reading the loaded image for code the analysis missed (function tables, built addresses)')
    subprocess.run([str(port.exe), '--game_data_root=' + str(port.files)], cwd=port.exe.parent,
                   env={**os.environ, 'X360PORT_DUMP_IMAGE': str(image)}, timeout=600)
    if not image.is_file():
        log('- scan: the game did not write its image; skipped')
        return
    found = scanner.scan(image, port.project / 'generated/default', port.manifest)
    added = declare_functions(port.manifest, ['0x%08X' % a for a in found], note='x360port scan')
    image.unlink(missing_ok=True)
    done.write_text(json.dumps({'found': len(found), 'declared': added}) + '\n', encoding='utf-8')
    log(f'- scan: {added} entry point(s) declared')
    if not added:
        return
    # A scan address can be the middle of a function the analysis had not found yet (no label to reject it by):
    # declared, it cuts that function in two and the function's own branches across the cut become
    # REX_FATAL("Unresolved branch from A to B"). Every scan address between A and B goes, and the game is translated
    # again, until no branch crosses one.
    for _ in range(5):
        port.stamp.unlink(missing_ok=True)
        step_codegen(port, args)
        crossing = set()
        text_scan = port.manifest.read_text(encoding='utf-8')
        scanned = [int(m, 16) for m in re.findall(r'^(0x[0-9A-Fa-f]+)\s*=.*# x360port scan', text_scan, re.M)]
        for f in (port.project / 'generated/default').glob('*.cpp'):
            for a, b in re.findall(r'Unresolved branch from 0x([0-9A-Fa-f]+) to 0x([0-9A-Fa-f]+)',
                                   f.read_text(encoding='utf-8', errors='replace')):
                lo, hi = sorted((int(a, 16), int(b, 16)))
                crossing.update(s for s in scanned if lo < s <= hi)
        if crossing:
            removed = remove_functions(port.manifest, crossing)
            log(f'- scan: {removed} entry point(s) cut a function in two; taken out, translating again')
            continue
        # The rest: the analysis ended a function early (at a blr in its middle), and a branch of its own past that
        # point has no target. When both ends of the branch lie between the function's start and the next
        # registered function, that next start is the function's real end.
        ends = function_ends_to_extend(port)
        if not ends:
            break
        log(f'- scan: {len(ends)} function(s) ended before their own branches; extended, translating again')
        set_function_ends(port.manifest, ends)
    run(['cmake', '--build', port.build, *parallel_args(args.jobs), '--target', NAME])


def function_ends_to_extend(port):
    """{function start: end} for the Unresolved branches inside the span between a function and the next one."""
    import bisect
    gen = port.project / 'generated/default'
    starts = set()
    for f in gen.glob('*_register.cpp'):
        starts.update(int(m, 16) for m in re.findall(r'SetFunction\(0x([0-9A-Fa-f]+)', f.read_text(encoding='utf-8')))
    starts = sorted(starts)
    ends = {}

    def extend(a, b):
        i = bisect.bisect_right(starts, a) - 1
        if i < 0 or i + 1 >= len(starts):
            return
        s, n = starts[i], starts[i + 1]
        if s <= min(a, b) and max(a, b) < n:
            ends[s] = n

    for f in gen.glob('*.cpp'):
        text = f.read_text(encoding='utf-8', errors='replace')
        for a, b in re.findall(r'Unresolved branch from 0x([0-9A-Fa-f]+) to 0x([0-9A-Fa-f]+)', text):
            extend(int(a, 16), int(b, 16))
        # The same cut without the comment: a goto to a label the function does not hold (the code past the end the
        # analysis found), which does not compile.
        # A function can also hold the start of another one (an entry the analysis registered inside it), so the new
        # end is the first function after its last label, not after its start.
        parts = re.split(r'^DEFINE_REX_FUNC\(sub_([0-9A-Fa-f]{8})\)', text, flags=re.M)
        for k in range(1, len(parts) - 1, 2):
            s, body = int(parts[k], 16), parts[k + 1]
            labels = {int(x, 16) for x in re.findall(r'^loc_([0-9A-Fa-f]{8}):', body, re.M)}
            missing = {int(x, 16) for x in re.findall(r'goto loc_([0-9A-Fa-f]{8});', body)} - labels
            if not missing:
                continue
            i = bisect.bisect_right(starts, max(labels | {s}))
            if i < len(starts) and s <= min(missing) and max(missing) < starts[i]:
                ends[s] = starts[i]
    return ends


def set_function_ends(manifest, ends):
    """Writes `0xSTART = { end = 0xEND }` for each function, replacing a plain declaration of it."""
    text = manifest.read_text(encoding='utf-8')
    lines = text.splitlines(keepends=True)
    out, done = [], set()
    for l in lines:
        m = re.match(r'^(0x[0-9A-Fa-f]+)\s*=', l)
        if m and int(m.group(1), 16) in ends:
            s = int(m.group(1), 16)
            out.append(f'0x{s:08X} = {{ end = 0x{ends[s]:08X} }}  # x360port end\n')
            done.add(s)
        else:
            out.append(l)
    text = ''.join(out)
    extra = ''.join(f'0x{s:08X} = {{ end = 0x{e:08X} }}  # x360port end\n' for s, e in sorted(ends.items()) if s not in done)
    if extra:
        if '[entrypoint.functions]\n' in text:
            text = text.replace('[entrypoint.functions]\n', '[entrypoint.functions]\n' + extra, 1)
        else:
            text = text.rstrip('\n') + '\n\n[entrypoint.functions]\n' + extra
    manifest.write_text(text, encoding='utf-8')


def remove_functions(manifest, addresses):
    """Takes entry points out of [entrypoint.functions]."""
    want = {a & 0xFFFFFFFF for a in addresses}
    lines = manifest.read_text(encoding='utf-8').splitlines(keepends=True)
    keep = [l for l in lines
            if not (re.match(r'^0x[0-9A-Fa-f]+\s*=', l) and int(l.split('=')[0], 16) in want)]
    manifest.write_text(''.join(keep), encoding='utf-8')
    return len(lines) - len(keep)


PC_SETTINGS = '''; PC video settings of this game (tools/x360port play reads them; a command-line option wins).
[video]
; Internal resolution: 1 = the game's own (720p), 2 = 1440p, 3 = 2160p (4K). Higher needs a stronger GPU.
resolution_scale = 1
; After the frame: none | fxaa | fxaa_extreme (anti-aliasing)
post_effect = none
; 1 = vertical sync, 0 = off (lower latency, may tear)
vsync = 1
; 1 = keep the game's 16:9 picture with bars; 0 = stretch it to the window (fills ultrawide screens)
letterbox = 1
; Anisotropic filtering: -1 = the game's own, 1 = 2x, 2 = 4x, 3 = 8x, 4 = 8x, 5 = 16x
anisotropic = -1
; GPU: -1 = any, 0, 1, 2... = that DXGI adapter (the launcher lists them by name)
gpu = -1
; native = Direct3D 12; vulkan = Direct3D 12 on Vulkan (vkd3d-proton + DXVK, when the graphics card supports Vulkan)
api = native
'''


def video_options(port):
    """The runtime options for <port>/pc-settings.ini (written with the defaults the first time)."""
    import configparser
    ini = port.dir / 'pc-settings.ini'
    if not ini.is_file():
        ini.write_text(PC_SETTINGS, encoding='utf-8')
    cfg = configparser.ConfigParser(inline_comment_prefixes=(';', '#'))
    try:
        cfg.read(ini, encoding='utf-8')
    except configparser.Error:
        return []
    v = cfg['video'] if cfg.has_section('video') else {}

    def number(key, default, low, high):
        try:
            return min(high, max(low, int(str(v.get(key, default)).strip())))
        except ValueError:
            return default

    out = [f'--resolution_scale={number("resolution_scale", 1, 1, 3)}']
    effect = str(v.get('post_effect', 'none')).strip().lower()
    out.append('--swap_post_effect=' + (effect if effect in ('none', 'fxaa', 'fxaa_extreme') else 'none'))
    out.append('--vsync' if number('vsync', 1, 0, 1) else '--no-vsync')
    out.append('--present_letterbox' if number('letterbox', 1, 0, 1) else '--no-present_letterbox')
    aniso = number('anisotropic', -1, -1, 5)
    if aniso >= 0:
        out.append(f'--anisotropic_override={aniso}')
    gpu = number('gpu', -1, -1, 64)
    if gpu >= 0:
        out.append(f'--d3d12_adapter={gpu}')
    return out


def input_options(port):
    """Controller options from input.ini (%APPDATA%/port-launcher, then the port folder; the launcher's Controllers
    page writes them). The runtime reads its pads itself through SDL3: the player's remaps reach it as an SDL mapping
    file (the controller database with them appended, so they win), and vibration as its own option. Which
    controller is player 1 and stick sensitivity have no counterpart in this runtime; the dead zone and the
    mouse sensitivity do."""
    import configparser
    cfg = configparser.ConfigParser(inline_comment_prefixes=(';', '#'), interpolation=None, strict=False)
    cfg.optionxform = str
    files = [Path(os.environ.get('APPDATA', '')) / 'port-launcher/input.ini', port.dir / 'input.ini']
    try:
        cfg.read([f for f in files if f.is_file()], encoding='utf-8')
    except configparser.Error:
        return []
    section = cfg['input'] if cfg.has_section('input') else {}
    out = ['--vibration' if str(section.get('vibration', '1')).strip() != '0' else '--no-vibration']
    def percent(key, low, high):
        try:
            return min(max(int(str(section.get(key, '')).strip()), low), high)
        except ValueError:
            return None
    # Only what the player set: the runtime keeps its own defaults otherwise.
    dead = percent('stick_deadzone', 0, 50)
    if dead is not None:   # the runtime's dead zones are a fraction of the stick's range
        out += [f'--left_stick_deadzone_percentage={dead / 100:.2f}', f'--right_stick_deadzone_percentage={dead / 100:.2f}']
    mouse = percent('mouse_sensitivity', 10, 500)
    if mouse is not None:  # mouse look (keyboard and mouse mode): its multiplier, 100% = 1
        out.append(f'--mnk_sensitivity={mouse / 100:.2f}')
    mappings = [v.strip() for k, v in section.items() if k.lower().startswith('mapping.') and v.strip()]
    database = port.exe.parent / 'gamecontrollerdb.txt'
    if mappings or database.is_file():
        merged = port.build / 'controllers.txt'
        base = database.read_text(encoding='utf-8', errors='replace') if database.is_file() else ''
        merged.write_text(base + '\n# input.ini remaps\n' + '\n'.join(mappings) + '\n', encoding='utf-8')
        out.append(f'--hid_mappings_file={merged}')
    return out


def step_play(port, args):
    if not port.exe.is_file():
        raise SystemExit('The game is not built yet: install it from the launcher.')
    # Xbox Live Arcade games check their license and run as a trial without one (the runtime's default, 0): the
    # player's own package is the full game.
    licensed = [] if any(a.startswith('--license_mask') for a in args.extra) else ['--license_mask=1']
    given = {a.split('=', 1)[0].lstrip('-').removeprefix('no-') for a in args.extra if a.startswith('--')}
    video = [a for a in video_options(port) + input_options(port)
             if a.split('=', 1)[0].lstrip('-').removeprefix('no-') not in given]
    # [video] api = vulkan: Direct3D 12 on Vulkan through vkd3d-proton and DXVK (vulkan_layer.py).
    import configparser
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import vulkan_layer
    cfg = configparser.ConfigParser(inline_comment_prefixes=(';', '#'))
    try:
        cfg.read(port.dir / 'pc-settings.ini', encoding='utf-8')
    except configparser.Error:
        pass
    want_vulkan = cfg.get('video', 'api', fallback='native').strip().lower() == 'vulkan'
    linked = port.build / 'sdk-prefix.txt'
    native_vulkan = linked.is_file() and Path(linked.read_text(encoding='utf-8').strip()).name.endswith('-vulkan')
    if native_vulkan and not any(a.startswith('--gpu_backend') for a in args.extra):
        # The runtime has its own Vulkan renderer (sdkvk): no translation layer.
        video.append('--gpu_backend=' + ('vulkan' if want_vulkan else 'd3d12'))
    if os.name == 'nt':
        vulkan_layer.stage(port.exe.parent, 'd3d12', want_vulkan and not native_vulkan, REPO / '.local/downloads/vulkan')
    r = subprocess.run([str(port.exe), '--game_data_root=' + str(port.files)] + licensed + video + args.extra,
                       cwd=port.exe.parent)
    sys.exit(r.returncode)


STEPS = {'sdk': step_sdk, 'sdkvk': step_sdkvk, 'msvcsdk': step_msvcsdk, 'init': step_init, 'learn': step_learn, 'codegen': step_codegen, 'prepare': step_prepare,
         'compile': step_compile, 'play': step_play,
         'all': lambda p, a: (step_prepare(p, a), step_compile(p, a))}


def main():
    if os.name != 'nt':
        sys.path.insert(0, str(REPO / 'tools'))
        from native_profile import environment
        os.environ.update(environment())
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('step', choices=STEPS)
    ap.add_argument('--port', default='.')
    ap.add_argument('--jobs', type=int, default=env_jobs() or max(1, (os.cpu_count() or 2) - 1))
    ap.add_argument('--force', action='store_true')
    # play: any other option goes to the game (e.g. --fullscreen=true).
    args, args.extra = ap.parse_known_args()
    if args.extra and args.step != 'play':
        ap.error('unknown options: ' + ' '.join(args.extra))
    STEPS[args.step](Port(args.port), args)


if __name__ == '__main__':
    main()
