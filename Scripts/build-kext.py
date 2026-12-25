#!/usr/bin/env python3
"""Build BigSurface.kext from this repository with Apple's command line tools only (no Xcode project).

    git submodule update --init
    python3 Scripts/build-kext.py [--zip]

The result is build/kext/BigSurface.kext with the helper kexts in its PlugIns folder.
--zip also makes build/BigSurface-<release>.zip, with the release number from Scripts/version.txt.
The first run downloads the headers of Lilu and VirtualSMC into build/kext-deps.
"""
import os, plistlib, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / 'build'
DEPS, OBJ, PARTS, OUT = BUILD / 'kext-deps', BUILD / 'kext-obj', BUILD / 'kext-parts', BUILD / 'kext'
# The kext's own version. BigSurfaceHIDDriver only loads with BigSurface 1.1 or later, so this must not
# go below that, whatever the release is called.
KEXT_VERSION = '1.2.0'
RELEASE = (ROOT / 'Scripts/version.txt').read_text().strip()
PINS = {
    'Lilu': ('https://github.com/acidanthera/Lilu.git', 'e4748cc081bf060302c7d3c44a643ce1d11b7e1d'),              # 1.7.2
    'VirtualSMC': ('https://github.com/acidanthera/VirtualSMC.git', 'b15991dd87e36a102bf159ea56490e3126245590'),  # 1.3.8
}
MIN_MACOS = '10.12'
TOOL = ['xcrun', 'clang++', '-arch', 'x86_64', '-mmacosx-version-min=' + MIN_MACOS]
# Function to call when a kext is loaded
START = {'BigSurface': 'bigsurface_kext_start'}
PLUGINS = ('VoodooGPIO', 'VoodooSerial', 'VoodooInput', 'BigSurfaceHIDDriver')


def kexts():
    """name, bundle id, version, source folder, extra include folders"""
    d, main = ROOT / 'Dependencies', ROOT / 'BigSurface/BigSurface'
    return [
        ('VoodooGPIO', 'org.coolstar.VoodooGPIO', '1.2.0', d / 'VoodooGPIO/VoodooGPIO', []),
        ('VoodooSerial', 'com.xavier.VoodooSerial', '1.2', d / 'VoodooSerial/VoodooSerial', []),
        ('VoodooInput', 'me.kishorprins.VoodooInput', '1.1.3', d / 'VoodooInput/VoodooInput', []),
        ('BigSurface', 'com.xavier.BigSurface', KEXT_VERSION, main, [DEPS / 'Lilu/Lilu', DEPS / 'VirtualSMC']),
        # its multitouch engine includes "../../Dependencies/VoodooInput/..." relative to this repository
        ('BigSurfaceHIDDriver', 'com.xavier.BigSurfaceHIDDriver', '1.0.0', d / 'BigSurfaceHIDDriver/BigSurfaceHIDDriver', [main]),
    ]


KMOD_INFO = '''#include <mach/mach_types.h>
#ifndef __APPLE_CC__
#define __APPLE_CC__ 6000
#endif
extern kern_return_t _start(kmod_info_t *, void *);
extern kern_return_t _stop(kmod_info_t *, void *);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL(%s, "%s", _start, _stop)
%s
__private_extern__ kmod_stop_func_t *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
'''


def run(cmd, cwd=None):
    r = subprocess.run([str(c) for c in cmd], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode:
        sys.exit('FAILED: %s\n%s' % (' '.join(str(c) for c in cmd), r.stdout))
    return r.stdout


def fetch():
    for name, (url, sha) in PINS.items():
        dest = DEPS / name
        if (dest / '.done').exists() and (dest / '.done').read_text() == sha:
            continue
        print('Downloading', name, flush=True)
        if dest.exists():
            shutil.rmtree(dest)
        dest.mkdir(parents=True)
        run(['git', 'init', '-q'], cwd=dest)
        run(['git', 'fetch', '-q', '--depth', '1', url, sha], cwd=dest)
        run(['git', '-c', 'advice.detachedHead=false', 'checkout', '-q', 'FETCH_HEAD'], cwd=dest)
        (dest / '.done').write_text(sha)


def extra_flags():
    # Newer clang turns global destructors (every OSMetaClass) into ___cxa_atexit calls, which the
    # kernel does not provide. Keep them in __mod_term_func like Xcode does for kexts.
    flag = ['-mllvm', '-disable-atexit-based-global-dtor-lowering']
    probe = OBJ / 'probe.cpp'
    probe.write_text('struct A { ~A(); }; A a;\n')
    r = subprocess.run(TOOL + ['-mkernel', '-fapple-kext', *flag, '-c', str(probe), '-o', str(OBJ / 'probe.o')], capture_output=True)
    return flag if r.returncode == 0 else []


def common_flags(name, version, includes):
    return ['-O2', '-g', '-mkernel', '-fno-builtin', '-fno-common', '-fno-stack-protector',
            '-fno-register-global-dtors-with-atexit', '-nostdinc',
            '-DKERNEL', '-DKERNEL_PRIVATE', '-DDRIVER_PRIVATE', '-DAPPLE', '-DNeXT', '-D__APPLE__', '-D__MACH__',
            '-DPRODUCT_NAME=' + name, '-DMODULE_VERSION=' + version,
            '-I', ROOT / 'MacKernelSDK/Headers', *[x for i in includes for x in ('-I', i)],
            '-w', '-fdebug-compilation-dir=.', '-ffile-prefix-map=%s=/BigSurface' % ROOT]


def subst(obj, values):
    if isinstance(obj, dict):
        return {k: subst(v, values) for k, v in obj.items()}
    if isinstance(obj, list):
        return [subst(v, values) for v in obj]
    if isinstance(obj, str):
        for k, v in values.items():
            obj = obj.replace('$(%s)' % k, v)
        if '$(' in obj:
            sys.exit('unresolved build setting in Info.plist: ' + obj)
    return obj


def build(name, ident, version, srcdir, includes, extra):
    objdir = OBJ / name
    objdir.mkdir()
    # Xcode's header map lets any project header be included by its bare name.
    hdirs = sorted({h.parent for h in srcdir.rglob('*') if h.suffix in ('.h', '.hpp')})
    flags = common_flags(name, version, [*includes, *hdirs])
    cxx = [*TOOL, *extra, '-std=gnu++14', '-fapple-kext', '-fno-exceptions', '-fno-rtti', '-nostdinc++', *flags]
    jobs, objects = [], []
    for s in sorted(srcdir.rglob('*.cpp')):
        o = objdir / (s.relative_to(srcdir).as_posix().replace('/', '_')[:-4] + '.o')
        jobs.append([*cxx, '-c', s, '-o', o])
        objects.append(o)
    info_c, info_o = objdir / (name + '_info.c'), objdir / (name + '_info.o')
    start = START.get(name)
    info_c.write_text(KMOD_INFO % (ident, version, 'extern kern_return_t %s(kmod_info_t *, void *);\n__private_extern__ kmod_start_func_t *_realmain = %s;' % (start, start)
                                   if start else '__private_extern__ kmod_start_func_t *_realmain = 0;'))
    jobs.append([*['clang' if t == 'clang++' else t for t in TOOL], '-std=gnu11', *flags, '-c', info_c, '-o', info_o])
    objects.append(info_o)
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        list(pool.map(run, jobs))

    contents = PARTS / (name + '.kext') / 'Contents'
    (contents / 'MacOS').mkdir(parents=True)
    exe = contents / 'MacOS' / name
    run(['xcrun', 'ld', '-arch', 'x86_64', '-kext', '-undefined', 'dynamic_lookup', '-no_fixup_chains',
         '-macos_version_min', MIN_MACOS, '-o', exe, *objects, ROOT / 'MacKernelSDK/Library/x86_64/libkmod.a'])
    run(['xcrun', 'strip', '-S', exe])

    info = subst(plistlib.loads((srcdir / 'Info.plist').read_bytes()), {
        'EXECUTABLE_NAME': name, 'PRODUCT_NAME': name, 'PRODUCT_BUNDLE_IDENTIFIER': ident,
        'MARKETING_VERSION': version, 'CURRENT_PROJECT_VERSION': version, 'MODULE_VERSION': version,
        'DEVELOPMENT_LANGUAGE': 'en', 'PRODUCT_BUNDLE_PACKAGE_TYPE': 'KEXT'})
    for k, v in (('CFBundleDevelopmentRegion', 'en'), ('CFBundleExecutable', name), ('CFBundleIdentifier', ident),
                 ('CFBundleInfoDictionaryVersion', '6.0'), ('CFBundleName', name), ('CFBundlePackageType', 'KEXT'),
                 ('CFBundleShortVersionString', version), ('CFBundleVersion', version)):
        info.setdefault(k, v)
    (contents / 'Info.plist').write_bytes(plistlib.dumps(info))

    if ' _kmod_info' not in run(['xcrun', 'nm', exe]):
        sys.exit(name + ': kmod_info is missing')
    bad = {'___cxa_atexit', '___chkstk_darwin', '___memcpy_chk', '___memset_chk', '___stack_chk_fail_local'} & set(run(['xcrun', 'nm', '-u', exe]).split())
    if bad:
        sys.exit('%s uses functions the kernel does not have: %s' % (name, ' '.join(bad)))
    print('Built %s %s (%d sources)' % (name, version, len(objects) - 1), flush=True)


def main():
    if sys.argv[1:] not in ([], ['--zip']):
        sys.exit(__doc__)
    if not (ROOT / 'MacKernelSDK/Headers').is_dir() or not all(k[3].is_dir() for k in kexts()):
        sys.exit('Submodules are missing. Run: git submodule update --init')
    fetch()
    for d in (OBJ, PARTS, OUT):
        if d.exists():
            shutil.rmtree(d)
        d.mkdir(parents=True)
    extra = extra_flags()
    for k in kexts():
        build(*k, extra)
    kext = OUT / 'BigSurface.kext'
    shutil.copytree(PARTS / 'BigSurface.kext', kext)
    for p in PLUGINS:
        shutil.copytree(PARTS / (p + '.kext'), kext / 'Contents/PlugIns' / (p + '.kext'))
    print('Done:', kext)
    if '--zip' in sys.argv:
        archive = BUILD / ('BigSurface-%s.zip' % RELEASE)
        archive.unlink(missing_ok=True)
        shutil.copy(ROOT / 'LICENSE.txt', OUT)
        run(['zip', '-qrX', archive, 'BigSurface.kext', 'LICENSE.txt'], cwd=OUT)
        print('Done:', archive)


if __name__ == '__main__':
    main()
