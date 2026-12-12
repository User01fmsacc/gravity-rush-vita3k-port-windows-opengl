"""Offline translation of the whole corpus.
usage: python build_all.py [--target vulkan|gl] [--no-opt]
  corpus/<hash>.gxp  ->  out/<hash>.spv  out/<hash>.json  out/glsl/<hash>.<stage>.glsl  out/manifest.json   (vulkan, default)
  corpus/<hash>.gxp  ->  out_gl/<hash>.<vert|frag>.glsl  out_gl/manifest.json                               (--target gl)"""
import glob, json, os, subprocess, sys, hashlib, concurrent.futures as cf, time
import program, gxp as G
HERE = os.path.dirname(os.path.abspath(__file__))
GLSLANG = os.environ.get('GLSLANG') or os.path.join(HERE, '..', 'third_party', 'glslang', 'bin', 'glslang.exe')
FORMAT_VERSION = 1


def one(path, opt=True):
    h = os.path.basename(path)[:-4]
    gb = open(path, 'rb').read()
    rec = dict(hash=h, ok=False)
    try:
        src, refl = program.translate(gb)
    except Exception as e:
        rec['error'] = f'{type(e).__name__}: {e}'
        return rec
    stage = refl['stage']
    os.makedirs(f'{HERE}/out/glsl', exist_ok=True)
    gl = f'{HERE}/out/glsl/{h}.{stage[:4]}.glsl'
    open(gl, 'w').write(src)
    spv = f'{HERE}/out/{h}.spv'
    cmd = [GLSLANG, '-V', '--target-env', 'vulkan1.1', '--spirv-val', '-S', 'frag' if stage == 'fragment' else 'vert', '-o', spv] + (['-O'] if opt else []) + [gl]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        rec['error'] = 'glslang: ' + (r.stdout + r.stderr)[:400]
        return rec
    refl.pop('smp_log', None)
    refl.update(format_version=FORMAT_VERSION, hash=h, gxp_size=len(gb), entry='main', spirv_file=f'{h}.spv',
                spirv_sha1=hashlib.sha1(open(spv, 'rb').read()).hexdigest()[:16], spirv_size=os.path.getsize(spv))
    json.dump(refl, open(f'{HERE}/out/{h}.json', 'w'), indent=1, sort_keys=True)
    try:
        import ubextent; ubextent.patch_json(f'{HERE}/out/{h}.json', spv)   # uniform_buffers[].used_words (see ubextent.py)
    except Exception as e:
        rec['ubextent_error'] = f'{type(e).__name__}: {e}'
    rec.update(ok=True, stage=stage, spirv_size=refl['spirv_size'])
    return rec


def one_gl(path):
    """Emit GLSL 430 core for the OpenGL backend (no SPIR-V / JSON sidecar; reuse out/<hash>.json)."""
    h = os.path.basename(path)[:-4]
    gb = open(path, 'rb').read()
    rec = dict(hash=h, ok=False)
    try:
        src, refl = program.translate(gb, 'gl')
    except Exception as e:
        rec['error'] = f'{type(e).__name__}: {e}'
        return rec
    stage = refl['stage']
    ext = 'vert' if stage == 'vertex' else 'frag'
    os.makedirs(f'{HERE}/out_gl', exist_ok=True)
    gl = f'{HERE}/out_gl/{h}.{ext}.glsl'
    open(gl, 'w').write(src)
    rec['glsl'] = os.path.basename(gl)
    # Best-effort offline syntax check with glslang's desktop-GLSL mode (no
    # -V/-G): plain default-block uniforms are valid for the GL driver but are
    # rejected by the SPIR-V paths, so do not use -G here. The authoritative
    # compile is on the target driver (plan Phase 2 acceptance).
    if os.path.isfile(GLSLANG):
        r = subprocess.run([GLSLANG, '-S', ext, gl], capture_output=True, text=True)
        if r.returncode != 0:
            rec['error'] = 'glslang: ' + (r.stdout + r.stderr)[:400]
            return rec
    rec.update(ok=True, stage=stage)
    return rec


def run_gl():
    files = sorted(glob.glob(f'{HERE}/corpus/*.gxp'))
    idx = {x['hash']: x for x in json.load(open(f'{HERE}/corpus/index.json'))}
    recs = []
    with cf.ThreadPoolExecutor(8) as ex:
        for r in ex.map(one_gl, files): recs.append(r)
    man = []
    for r in recs:
        e = dict(idx.get(r['hash'], {}))
        e.update(r)
        man.append(e)
    os.makedirs(f'{HERE}/out_gl', exist_ok=True)
    json.dump(dict(format_version=FORMAT_VERSION, count=len(man), translated=sum(1 for r in recs if r['ok']), shaders=man),
              open(f'{HERE}/out_gl/manifest.json', 'w'), indent=1)
    print(f'{sum(1 for r in recs if r["ok"])}/{len(recs)} shaders translated to GLSL 430')
    for r in recs:
        if not r['ok']: print('FAIL', r['hash'], r.get('error', '')[:200])


def main():
    argv = sys.argv[1:]
    target = 'vulkan'
    if '--target' in argv:
        i = argv.index('--target')
        if i + 1 >= len(argv) or argv[i + 1] not in ('vulkan', 'gl'):
            print('usage: python build_all.py [--target vulkan|gl] [--no-opt]')
            return 2
        target = argv[i + 1]
    if target == 'gl':
        run_gl()
        return 0
    opt = '--no-opt' not in argv
    t0 = time.time()
    files = sorted(glob.glob(f'{HERE}/corpus/*.gxp'))
    idx = {x['hash']: x for x in json.load(open(f'{HERE}/corpus/index.json'))}
    recs = []
    with cf.ThreadPoolExecutor(8) as ex:
        for r in ex.map(lambda p: one(p, opt), files): recs.append(r)
    man = []
    for r in recs:
        e = dict(idx.get(r['hash'], {}))
        e.update(r)
        man.append(e)
    ok = sum(1 for r in recs if r['ok'])
    json.dump(dict(format_version=FORMAT_VERSION, count=len(man), translated=ok, shaders=man),
              open(f'{HERE}/out/manifest.json', 'w'), indent=1)
    print(f'{ok}/{len(recs)} shaders translated, validated ({time.time() - t0:.0f}s)')
    for r in recs:
        if not r['ok']: print('FAIL', r['hash'], r.get('error', '')[:200])


if __name__ == '__main__':
    sys.exit(main())
