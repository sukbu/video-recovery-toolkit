"""Synthetic fixtures only. Python is a developer/test dependency, not an app dependency."""
import csv, hashlib, json, os, shutil, struct, subprocess, sys, tempfile, time
from datetime import datetime, timedelta
from pathlib import Path
exe=Path(sys.argv[1]).resolve()
ffmpeg=shutil.which('ffmpeg')
assert ffmpeg and shutil.which('ffprobe'), 'FFmpeg/FFprobe required for tests'
def run(*args, gpu='off', env=None):
    return subprocess.run([str(exe), *map(str,args), '--gpu', gpu], env=env, capture_output=True,
                          text=True, encoding='utf-8', errors='replace', timeout=120)
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def report(output):
    p=next(output.glob('run_*/report.json'))
    return {Path(r['path']).name:r for r in json.loads(p.read_text())['files']}
def remove_moov(data):
    result=bytearray(); pos=0
    while pos<len(data):
        size,typ=struct.unpack_from('>I4s',data,pos)
        if size==0: size=len(data)-pos
        assert size>=8 and size<=len(data)-pos and size!=1
        if typ!=b'moov':result+=data[pos:pos+size]
        pos+=size
    return result
with tempfile.TemporaryDirectory(prefix='vrt-test-') as tmp:
    d=Path(tmp); source=d/'media';source.mkdir(); normal=source/'healthy.mp4'
    subprocess.run([ffmpeg,'-hide_banner','-loglevel','error','-y','-f','lavfi','-i','testsrc2=size=320x180:rate=30','-f','lavfi','-i','sine=frequency=440','-t','4','-c:v','libx264','-pix_fmt','yuv420p','-c:a','aac','-movflags','+faststart',str(normal)],check=True)
    unicode=source/'녹화 café.mp4';shutil.copyfile(normal,unicode)
    missing=source/'missing.mp4';missing.write_bytes(remove_moov(normal.read_bytes()))
    cut=source/'truncated.mp4';data=normal.read_bytes();cut.write_bytes(data[:len(data)*55//100]);empty=source/'empty.mp4';empty.touch()
    sub=source/'nested';sub.mkdir();shutil.copyfile(normal,sub/'nested.mp4');(source/'ignored.txt').write_text('not media')
    old={p:sha(p) for p in source.rglob('*.mp4')}
    for mode,status in [('quick','PROBE_OK'),('sample','SAMPLE_OK'),('packet','PACKET_OK'),('deep','OK')]:
        output=d/mode;started=time.perf_counter();r=run(source,'-o',output,'--mode',mode,'--recursive','--jobs','2');assert r.returncode==2,(mode,r.returncode,r.stdout,r.stderr);rows=report(output)
        assert len(rows)==6,rows
        assert rows['healthy.mp4']['status']==status,rows
        assert rows[unicode.name]['status']==status,rows
        assert rows['nested.mp4']['status']==status,rows
        assert rows['missing.mp4']['status']=='MOOV_MISSING',rows
        assert rows['empty.mp4']['status']=='EMPTY',rows
        assert rows['truncated.mp4']['status']=='SUSPECT',rows
        print(f'PASS: {mode} / 6 files, recursive, Unicode, 2 workers ({time.perf_counter()-started:.2f}s)')

    naming_output = d / 'readable-names'
    naming_output.mkdir()
    now = datetime.now().replace(microsecond=0)
    prefixes = [f"run_{now + timedelta(seconds=offset):%Y-%m-%d_%H-%M-%S}_healthy_quick-scan"
                for offset in range(-1, 7)]
    for prefix in prefixes:
        (naming_output / prefix).mkdir()
        (naming_output / prefix / 'keep.txt').write_text('previous run')
    r = run(normal, '-o', naming_output)
    assert r.returncode == 0, (r.stdout, r.stderr)
    report_file = next(naming_output.glob('run_*/report.json'))
    assert report_file.parent.name in {prefix + '_2' for prefix in prefixes}, report_file
    elapsed = json.loads(report_file.read_text())['elapsed_ms']
    summary = f'Total time: {elapsed // 3600000:02d}:{elapsed // 60000 % 60:02d}:{elapsed // 1000 % 60:02d} ({elapsed} ms)'
    assert elapsed >= 0 and summary in r.stdout
    assert summary in (report_file.parent / 'report.txt').read_text(encoding='utf-8-sig')
    assert all((naming_output / prefix / 'keep.txt').read_text() == 'previous run' for prefix in prefixes)
    assert next((d / 'quick').glob('run_*/report.json')).parent.name.endswith('_media_quick-scan')
    if os.name != 'nt':
        deliberately_long = d / ('녹화: ' + '한글' * 20 + '.mp4')
        shutil.copyfile(normal, deliberately_long)
        unicode_output = d / 'unicode-name'
        r = run(deliberately_long, '-o', unicode_output)
        assert r.returncode == 0, (r.stdout, r.stderr)
        folder = next(unicode_output.glob('run_*'))
        label = folder.name.split('_', 3)[3].removesuffix('_quick-scan')
        assert label.startswith('녹화_ 한글') and len(label.encode('utf-8')) <= 56, folder
    print('PASS: local date and source labels, UTF-8-safe names, same-second collisions and matching total time')

    output=d/'repair';r=run(cut,'-o',output,'--repair','--no-reencode');assert r.returncode==2,(r.returncode,r.stdout,r.stderr);row=report(output)[cut.name];assert row['repair_status']=='UNCERTAIN' and row['recovered_duration_s']<row['duration_s'],row;assert Path(row['recovered_path']).is_file();print('PASS: actual FFmpeg partial repair: ',row['recovered_duration_s'],'of',row['duration_s'],'seconds')
    assert next(output.glob('run_*/report.json')).parent.name.endswith('_truncated_quick-repair')
    expected_extension = '.mkv' if row['method'] == 'remux_mkv' else '.mp4'
    assert Path(row['recovered_path']) == next(output.glob('run_*')) / 'recovered' / (cut.stem + expected_extension), row
    assert row['validation']=='sample' and row['validation_status']=='SAMPLE_OK',row
    assert list(output.rglob('*_sample.txt')) and not list(output.rglob('*_deep.txt'))
    print('PASS: default Quick + repair performs sampled validation, no deep scan')
    output=d/'deep-repair';r=run(cut,'-o',output,'--repair','--no-reencode','--validation','deep');row=report(output)[cut.name];assert r.returncode==2 and row['validation']=='deep' and row['validation_status']=='OK',row;assert list(output.rglob('*_deep.txt'));print('PASS: opt-in deep validation')
    output=d/'sample-remux';r=run(normal,'-o',output,'--force-repair','--no-reencode');row=report(output)[normal.name];assert row['repair_status']=='SAMPLE_VALIDATED' and row['validation_status']=='SAMPLE_OK',row;assert not list(output.rglob('*_deep.txt'));print('PASS: sampled candidate is never labelled VERIFIED')
    output=d/'deep-remux';r=run(normal,'-o',output,'--force-repair','--no-reencode','--validation','deep');row=report(output)[normal.name];assert r.returncode==0 and row['repair_status']=='VERIFIED' and row['validation_status']=='OK',row;print('PASS: deep validation with matching duration/tracks yields VERIFIED')

    names = d / 'names'
    nested = names / '2026-12-03'
    conflicting_dir = names / 'room.mp4'
    nested.mkdir(parents=True)
    conflicting_dir.mkdir()
    for place in (names, nested):
        shutil.copyfile(normal, place / '녹화 café.MP4')
    shutil.copyfile(normal, names / 'same-stem.avi')
    shutil.copyfile(normal, names / 'same-stem.mp4')
    shutil.copyfile(normal, names / 'room.avi')
    shutil.copyfile(normal, conflicting_dir / 'nested.mp4')
    for extension in ('mkv', 'mov'):
        subprocess.run([ffmpeg, '-v', 'error', '-i', str(normal), '-c', 'copy',
                        str(names / f'same-container.{extension}')], check=True)
    originals = {p: sha(p) for p in names.rglob('*') if p.is_file()}
    expected_names = {'녹화 café.MP4', '2026-12-03/녹화 café.MP4', 'same-stem (2).mp4', 'same-stem.mp4',
                      'room (2).mp4', 'room.mp4/nested.mp4', 'same-container.mkv', 'same-container.mov'}
    output = d / 'named'
    r = run(names, '-o', output, '--recursive', '--force-repair', '--no-reencode')
    assert r.returncode == 0, (r.stdout, r.stderr)
    session = next(output.glob('run_*'))
    final_folder = session / 'recovered'
    rows = json.loads((session / 'report.json').read_text(encoding='utf-8'))['files']
    named_paths = {Path(row['recovered_path']) for row in rows}
    assert {p.relative_to(final_folder).as_posix() for p in named_paths} == expected_names, rows
    assert {p for p in final_folder.rglob('*') if p.is_file()} == named_paths
    assert {p: sha(p) for p in originals} == originals
    print('PASS: original names, case, nested duplicate names, real container extensions and collision suffixes')

    legacy_run = d / 'old run'
    old_attempts = legacy_run / 'recovered' / '102'
    old_attempts.mkdir(parents=True)
    old_mp4 = old_attempts / 'untrunc_ref1.mp4'
    shutil.copyfile(normal, old_mp4)
    report_path = legacy_run / 'report.csv'
    same_name = '녹화, café.mp4'
    headers = ('path', 'repair', 'method', 'recovered_path', 'note')
    records = [
        (source / '녹화, café.mov', 'UNCERTAIN', 'remux_mp4', old_mp4, 'A note with "quotes"\nand a newline'),
        (source / same_name, 'UNCERTAIN', 'untrunc_ref1', old_mp4, ''),
        (source / 'no-output.mp4', 'FAILED', '', '', ''),
    ]
    with report_path.open('w', encoding='utf-8-sig', newline='') as handle:
        writer = csv.writer(handle, quoting=csv.QUOTE_ALL)
        writer.writerow(headers)
        writer.writerows(records)
    def export_run():
        return subprocess.run([str(exe), '--export-named', str(legacy_run)], capture_output=True, text=True,
                              encoding='utf-8', timeout=120)
    result = export_run()
    assert result.returncode == 0, (result.stdout, result.stderr)
    export = legacy_run / 'recovered_named'
    for name in (same_name, '녹화, café (2).mp4'):
        assert sha(export / name) == sha(old_mp4)
    assert 'UNCERTAIN' in (export / 'Export_Report.txt').read_text(encoding='utf-8-sig')
    with report_path.open('a', encoding='utf-8', newline='') as handle:
        writer = csv.writer(handle, quoting=csv.QUOTE_ALL)
        writer.writerow((source / 'outside.mp4', 'UNCERTAIN', 'remux_mp4', normal, 'Outside the run'))
        if os.name != 'nt':
            link = old_attempts / 'linked.mp4'
            link.symlink_to(normal)
            writer.writerow((source / 'linked.mp4', 'UNCERTAIN', 'remux_mp4', link, 'Linked file'))
    result = export_run()
    assert result.returncode == 2, (result.stdout, result.stderr)
    repeated = legacy_run / 'recovered_named (2)'
    assert {p.name for p in repeated.glob('*.mp4')} == {same_name, '녹화, café (2).mp4'}
    assert sha(old_mp4) == sha(normal)
    print('PASS: native old-run export, BOM, quoted fields, converted names, repeated runs and out-of-scope candidates')
    # A test double verifies argument routing and candidate validation, not real Untrunc recovery.
    if os.name!='nt':
        fake=d/'untrunc-test-double';fake.write_text('#!/bin/sh\nwhile [ "$1" != "-dst" ]; do shift; done\ncp -- "$3" "$2"\n');fake.chmod(0o755)
        output=d/'reference';r=run(missing,'-o',output,'--repair','--untrunc',fake,'--reference',normal);assert r.returncode==2,(r.returncode,r.stdout,r.stderr);row=report(output)[missing.name];assert row['repair_status']=='UNCERTAIN' and row['method'].startswith('untrunc_ref'),row;print('PASS: Untrunc test-double routing and sample validation; original completeness stays uncertain')
        assert Path(row['recovered_path']) == next(output.glob('run_*')) / 'recovered' / missing.name, row
        output=d/'auto-ref';r=run(missing,'-o',output,'--repair','--untrunc',fake);assert r.returncode==2;row=report(output)[missing.name];assert row['repair_status']=='UNCERTAIN',row;print('PASS: automatic sibling reference selection (test double)')

        ffdir = d / 'gpu-tools'
        ffdir.mkdir()
        shutil.copyfile(Path(__file__).with_name('ffmpeg_gpu_double.py'), ffdir / 'ffmpeg')
        (ffdir / 'ffmpeg').chmod(0o755)
        (ffdir / 'ffprobe').symlink_to(shutil.which('ffprobe'))

        def run_gpu(scenario, output, *args, gpu='auto'):
            env = dict(os.environ, VRT_TEST_GPU=scenario, VRT_TEST_REAL_FFMPEG=ffmpeg)
            result = run(*args, '-o', output, '--ffmpeg-dir', ffdir, gpu=gpu, env=env)
            assert result.returncode == 0, (scenario, result.stdout, result.stderr)
            return report(output)

        long_clip = d / 'long.mp4'
        subprocess.run([ffmpeg, '-v', 'error', '-stream_loop', '1', '-i', str(normal),
                        '-c', 'copy', str(long_clip)], check=True)
        for scenario, decoder in (('decode-ok', 'cuda'), ('window-error', 'cpu'), ('no-device', 'cpu')):
            output = d / scenario
            row = run_gpu(scenario, output, long_clip, '--mode', 'sample')[long_clip.name]
            assert row['status'] == 'SAMPLE_OK' and row['scan_decoder'] == decoder, row
            gpu_logs = list(output.rglob('*_sample_gpu_cuda.txt'))
            cpu_logs = list(output.rglob('*_sample.txt'))
            expected_logs = {'decode-ok': (3, 0), 'window-error': (2, 3), 'no-device': (0, 3)}
            assert (len(gpu_logs), len(cpu_logs)) == expected_logs[scenario], (gpu_logs, cpu_logs)

        for mode, gpu in (('quick', 'auto'), ('packet', 'auto'), ('deep', 'off')):
            output = d / f'no-gpu-{mode}'
            row = run_gpu('decode-ok', output, normal, '--mode', mode, gpu=gpu)[normal.name]
            assert row['scan_decoder'] == ('cpu' if mode == 'deep' else ''), row
            assert not list(output.rglob('*_gpu_*.txt'))
        print('PASS: GPU decoder selection, CPU retry from the first window, no device and GPU opt-out (test double)')

        output = d / 'mkv-fallback'
        row = run_gpu('force-mkv', output, normal, '--force-repair', '--no-reencode', gpu='off')[normal.name]
        assert row['method'] == 'remux_mkv' and Path(row['recovered_path']).name == 'healthy.mkv', row
        print('PASS: MP4-to-MKV fallback keeps the stem and uses the actual container extension')

        for scenario, method in (('encode-ok', 'salvage_h264_nvenc'), ('encode-error', 'salvage_h264')):
            output = d / scenario
            row = run_gpu(scenario, output, normal, '--force-repair', '--validation', 'deep')[normal.name]
            assert row['repair_status'] == 'VERIFIED' and row['method'] == method, row
            assert row['validation_decoder'] == 'cuda' and Path(row['recovered_path']).is_file(), row
            if scenario == 'encode-error':
                assert not list(output.rglob('salvage_h264_nvenc.mp4'))
        print('PASS: GPU encoding route and fallback to libx264 after a failed partial output (test double)')
    assert {p:sha(p) for p in old}==old
    print('PASS: all six original SHA-256 hashes unchanged')
