#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Video Recovery Toolkit 1.2 — Local video diagnosis and recovery (GUI + CLI)."""
from __future__ import annotations
import argparse, csv, datetime as dt, json, math, os, queue, shutil, struct
import subprocess, sys, tempfile, threading, time, uuid
from dataclasses import asdict, dataclass, field
from pathlib import Path

VERSION = '1.2.0'
EXTS = {'.mp4','.mov','.m4v','.mkv','.avi','.webm','.wmv','.flv','.ts','.m2ts','.mts','.mpg','.mpeg','.3gp','.vob','.mxf','.asf','.ogv'}
MP4_EXTS = {'.mp4','.mov','.m4v','.3gp'}
LABELS = {'OK':'Deep scan passed','PROBE_OK':'Quick scan passed','SAMPLE_OK':'Sample scan passed','PACKET_OK':'Packet scan passed','SUSPECT':'Suspected damage','UNREADABLE':'Unreadable','MOOV_MISSING':'Missing moov suspected','EMPTY':'Empty file','CHECK_FAILED':'Check failed','CANCELLED':'Cancelled'}
REPAIR_LABELS = {'':'—','SKIPPED':'Not a repair target','REFERENCE_REQUIRED':'Matching reference required','UNTRUNC_REQUIRED':'Untrunc required','VERIFIED':'Recovered file passed','UNCERTAIN':'Playable candidate / completeness unknown','UNVERIFIED':'Unverified candidate retained','FAILED':'Repair failed','CANCELLED':'Cancelled'}
IO_TERMS = ('permission denied','access is denied','input/output error','i/o error','no such file or directory','no space left on device','not enough space','device not ready','error reading file')
TOOL_TERMS = ('decoder not found','unknown decoder','decoding requested, but no decoder found','unsupported codec','unknown encoder','unrecognized option','option not found','error parsing options','protocol not on whitelist')

class Cancelled(Exception): pass

@dataclass
class Record:
    path: str
    size_bytes: int = 0
    status: str = 'CHECK_FAILED'
    duration_s: float | None = None
    decoded_s: float | None = None
    frames: int = 0
    video: str = ''
    audio: str = ''
    video_count: int = 0
    audio_count: int = 0
    container: str = ''
    boxes: str = ''
    note: str = ''
    repair_status: str = ''
    method: str = ''
    recovered_path: str = ''
    recovered_duration_s: float | None = None
    candidates: list = field(default_factory=list)
    logs: list = field(default_factory=list)


def now(): return dt.datetime.now().astimezone().isoformat(timespec='seconds')
def number(v):
    try:
        x = float(v)
        return x if math.isfinite(x) else None
    except (ValueError, TypeError): return None

def inside(path, base):
    try: path.relative_to(base); return True
    except ValueError: return False

def find_tools(folder=None):
    # Prefer an explicit directory; otherwise check PATH and the adjacent bin directory.
    names = ('ffmpeg.exe','ffprobe.exe') if os.name == 'nt' else ('ffmpeg','ffprobe')
    candidates = []
    if folder:
        p = Path(folder).expanduser().resolve()
        candidates = [p, p/'bin']
    else:
        here = Path(__file__).resolve().parent
        candidates = [here/'ffmpeg'/'bin', here/'bin', here]
    for p in candidates:
        pair = tuple(str(p/n) for n in names)
        if all(Path(x).is_file() for x in pair): return pair
    if not folder:
        pair = tuple(shutil.which(n) for n in names)
        if all(pair): return pair
    raise RuntimeError('FFmpeg and FFprobe not found. Add both to PATH or select their bin folder.')

def boxes_info(path):
    """Read top-level MP4 box headers and seek past large mdat payloads. Not a complete ISO BMFF validator."""
    types, issue = [], ''
    try:
        end = path.stat().st_size
        with path.open('rb') as f:
            pos = 0
            for _ in range(20000):
                if pos == end: break
                if end-pos < 8: issue = 'Incomplete box header at end of file'; break
                f.seek(pos); head = f.read(8)
                if len(head) < 8: issue = 'Could not read header'; break
                size, raw = struct.unpack('>I4s',head)
                if not all(32 <= b <= 126 for b in raw):
                    issue = 'Unrecognized box type'; break
                typ = raw.decode('ascii'); types.append(typ); header = 8
                if size == 1:
                    extended = f.read(8); header = 16
                    if len(extended) < 8: issue = 'Incomplete extended-size header'; break
                    size = struct.unpack('>Q',extended)[0]
                elif size == 0: size = end-pos
                if typ == 'uuid': header += 16
                if size < header: issue = f'{typ} has an invalid size'; break
                if pos+size > end: issue = f'{typ} box extends beyond end of file'; break
                pos += size
            else: issue = 'Box inspection limit reached'
    except OSError as e: issue = str(e)
    unique = list(dict.fromkeys(types))
    return unique, ', '.join(unique) + ((' | '+issue) if issue else ''), issue


def discover(root, recursive, output, selected=None, warn=lambda x:None, check_cancel=lambda:None):
    if selected is not None:
        return list(dict.fromkeys(Path(p).absolute() for p in selected))
    if root.is_file(): return [root]
    if not root.is_dir(): raise ValueError(f'Path not found: {root}')
    def is_link(p):
        try:
            return p.is_symlink() or getattr(p,'is_junction',lambda:False)() or bool(getattr(p.lstat(),'st_file_attributes',0) & 0x400)
        except OSError: return True
    files = []
    for base, dirs, names in os.walk(root, followlinks=False, onerror=lambda e: warn(str(e))):
        check_cancel()
        base = Path(base)
        dirs[:] = [d for d in dirs if not is_link(base/d) and not inside((base/d).resolve(), output) and d.lower() not in {'$recycle.bin','system volume information'}]
        for n in names:
            check_cancel()
            p = base/n
            if p.suffix.lower() in EXTS and not is_link(p) and not inside(p.resolve(),output): files.append(p)
        if not recursive: break
    return sorted(files,key=lambda p:str(p).casefold())


class Engine:
    def __init__(self, ffmpeg, ffprobe, session, cancel, emit=lambda *a:None, untrunc=None):
        self.ffmpeg, self.ffprobe = ffmpeg, ffprobe
        self.session, self.cancel, self.emit = session, cancel, emit
        self.logdir = session/'logs'; self.logdir.mkdir(parents=True,exist_ok=True)
        self.index = 0
        self.untrunc = untrunc

    def check_cancel(self):
        if self.cancel.is_set(): raise Cancelled()

    def run(self, args, rec, tag, timeout=None, duration=None):
        """Pass arguments without a shell, stream logs to disk, and terminate the child on cancellation."""
        self.check_cancel(); self.index += 1
        stem = f'{self.index:06d}_{tag}'
        log = self.logdir/(stem+'.txt'); out = self.logdir/(stem+'.stdout.tmp')
        rec.logs.append(str(log.relative_to(self.session)))
        start = time.monotonic(); timedout = False; cancelled = False; last = 0
        with log.open('wb') as err, out.open('wb') as stdout:
            err.write(('COMMAND (JSON argument list): '+json.dumps(args,ensure_ascii=False)+'\n\n').encode('utf-8')); err.flush()
            proc = subprocess.Popen(args,stdin=subprocess.DEVNULL,stdout=stdout,stderr=err,
                     creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0) if os.name=='nt' else 0)
            try:
                while proc.poll() is None:
                    elapsed = time.monotonic()-start
                    if self.cancel.is_set() or (timeout and elapsed > timeout):
                        cancelled = self.cancel.is_set(); timedout = not cancelled
                        proc.terminate()
                        try: proc.wait(timeout=3)
                        except subprocess.TimeoutExpired: proc.kill(); proc.wait()
                        break
                    if duration and elapsed-last >= 1:
                        last = elapsed
                        try:
                            with out.open('rb') as rf:
                                rf.seek(max(0,out.stat().st_size-4096)); tail=rf.read().decode('utf-8','replace')
                            _,sec = progress(tail)
                            if sec is not None: self.emit('detail',f'{tag}: {min(100,100*sec/duration):.0f}% ({sec:.1f}/{duration:.1f}s)')
                        except OSError: pass
                    time.sleep(.10)
            except BaseException:
                if proc.poll() is None: proc.kill(); proc.wait()
                raise
            code = proc.wait()
        # Bound memory use even with many errors; retain full stderr in the log.
        with log.open('rb') as f:
            f.readline(); f.readline(); errtext=f.read(1000000).decode('utf-8','replace').strip()
        try:
            if tag.endswith('probe'):
                stdout_text=out.read_text(encoding='utf-8',errors='replace')
            else:
                with out.open('rb') as f:
                    f.seek(max(0,out.stat().st_size-65536)); stdout_text=f.read().decode('utf-8','replace')
            with log.open('ab') as f:
                f.write((f'\n\nEXIT: {code}; elapsed={time.monotonic()-start:.2f}s\n'+ ('TIMEOUT\n' if timedout else '') + ('CANCELLED\n' if cancelled else '')+'\nSTDOUT (probe or progress tail):\n'+stdout_text).encode('utf-8','replace'))
        finally: out.unlink(missing_ok=True)
        if cancelled: raise Cancelled()
        return code, stdout_text, errtext, timedout

    def probe(self,path,rec,tag='source_probe'):
        return self.run([self.ffprobe,'-v','error','-protocol_whitelist','file,pipe','-show_format','-show_streams','-of','json',str(path)],rec,tag,timeout=120)

    def diagnose(self,path,quick=False,mode=None):
        mode = mode or ('quick' if quick else 'deep')
        rec=Record(str(path)); self.check_cancel()
        try:
            rec.size_bytes=path.stat().st_size
            if not rec.size_bytes: rec.status='EMPTY'; rec.note='0 bytes'; return rec
            box_types=[]; box_issue=''
            if path.suffix.lower() in MP4_EXTS:
                box_types,rec.boxes,box_issue=boxes_info(path)
            code,out,err,timeout=self.probe(path,rec)
            if timeout: rec.note='FFprobe exceeded its 120-second timeout. Damage is not established.'; return rec
            try: data=json.loads(out)
            except (json.JSONDecodeError,TypeError): data={}
            streams=data.get('streams',[]) or []
            vs=[s for s in streams if s.get('codec_type')=='video' and not s.get('disposition',{}).get('attached_pic',0)]
            aus=[s for s in streams if s.get('codec_type')=='audio']
            rec.video_count,rec.audio_count=len(vs),len(aus)
            rec.video='; '.join(f"{s.get('codec_name','?')} {s.get('width','?')}x{s.get('height','?')} {s.get('avg_frame_rate','?')}fps" for s in vs)
            rec.audio='; '.join(f"{s.get('codec_name','?')} {s.get('sample_rate','?')}Hz {s.get('channels','?')}ch" for s in aus)
            fmt=data.get('format',{}) or {}; rec.container=fmt.get('format_name','')
            d=number(fmt.get('duration')); ds=[number(s.get('duration')) for s in vs+aus]; ds=[x for x in ds if x is not None and x>0]
            rec.duration_s=d if d is not None and d>0 else (max(ds) if ds else None)
            if code != 0 or not vs:
                if is_tool_error(err): rec.status='CHECK_FAILED'
                elif 'mdat' in box_types and ('moov' not in box_types or 'moov atom not found' in err.lower()): rec.status='MOOV_MISSING'
                else: rec.status='UNREADABLE'
                rec.note=compact(err or 'No playable video stream found')
                return rec
            if mode == 'quick':
                rec.status='SUSPECT' if err or box_issue else 'PROBE_OK'
                rec.note=compact('; '.join(x for x in [err,box_issue,'Full frame decoding was skipped'] if x))
                return rec
            if mode in {'sample','packet'}:
                # Sample three short windows without decoding the intervening hours.
                # Packet mode reads the entire compressed stream, but does not decode it.
                notes=[x for x in [err,box_issue] if x]
                if mode=='sample':
                    d=rec.duration_s
                    offsets=sorted(set([0.0, max(0,(d or 0)/2-1), max(0,(d or 0)-3)]))
                    for offset in offsets:
                        self.check_cancel()
                        self.emit('detail',f'Sample at {offset:.1f}s')
                        cmd=[self.ffmpeg,'-hide_banner','-nostdin','-v','error','-nostats','-progress','pipe:1','-protocol_whitelist','file,pipe','-ss',str(offset),'-i',str(path),'-t','2','-map','0:V','-map','0:a?','-fps_mode','passthrough','-abort_on','empty_output_stream','-f','null','-']
                        rc,st,de,to=self.run(cmd,rec,'sample',timeout=120)
                        frames,_=progress(st); rec.frames+=frames
                        if to or is_tool_error(de): rec.note=compact(de or 'Sample timed out'); return rec
                        if rc or de or not frames: notes.append(f'Sample {offset:.1f}s: {de or "No decoded frames / nonzero exit"}')
                    rec.status='SUSPECT' if notes else 'SAMPLE_OK'
                    rec.note=compact('; '.join(notes)) or 'Sampled start/middle/end where duration available; intervening frames not checked'
                else:
                    cmd=[self.ffmpeg,'-hide_banner','-nostdin','-v','error','-nostats','-progress','pipe:1','-protocol_whitelist','file,pipe','-i',str(path),'-map','0:V','-map','0:a?','-c','copy','-f','null','-']
                    rc,st,de,to=self.run(cmd,rec,'packets',duration=rec.duration_s)
                    packets,end=progress(st)
                    if to or is_tool_error(de): rec.note=compact(de or 'Packet scan timed out'); return rec
                    if rc or de or not packets or duration_loss(rec.duration_s,end): notes.append(de or 'Packet read ended early or returned no video packets')
                    rec.status='SUSPECT' if notes else 'PACKET_OK'
                    rec.note=compact('; '.join(notes)) or 'Compressed packets read; frames not decoded'
                return rec
            # Decode the whole file where possible, recording frame count and time even if errors occur.
            args=[self.ffmpeg,'-hide_banner','-nostdin','-v','error','-nostats','-progress','pipe:1','-protocol_whitelist','file,pipe','-i',str(path),'-map','0:V','-map','0:a?','-fps_mode','passthrough','-abort_on','empty_output_stream','-f','null','-']
            rc,out,derr,_=self.run(args,rec,'decode',duration=rec.duration_s)
            rec.frames,rec.decoded_s=progress(out)
            notes=[x for x in [err,box_issue,derr] if x]
            short=duration_loss(rec.duration_s,rec.decoded_s)
            if short: notes.append('Decoded end time is significantly shorter than reported duration (timestamps may differ)')
            if not rec.frames: notes.append('No decoded video frames found')
            if is_tool_error(derr): rec.status='CHECK_FAILED'
            elif rc or notes or not rec.frames: rec.status='SUSPECT'
            else: rec.status='OK'
            rec.note=compact('; '.join(notes)) or 'No FFmpeg errors detected in the mapped video/audio streams'
        except Cancelled: raise
        except (OSError,ValueError,RuntimeError) as e: rec.status='CHECK_FAILED'; rec.note=str(e)
        return rec

    def repair_reference(self,rec,base,references):
        self.check_cancel()
        if not self.untrunc:
            rec.repair_status='UNTRUNC_REQUIRED'; rec.note=compact(rec.note+' | Install/select anthwlock untrunc to attempt reference recovery.'); return
        if not references:
            rec.repair_status='REFERENCE_REQUIRED'; rec.note=compact(rec.note+' | Select a healthy recording with the same encoder and settings.'); return
        source=Path(rec.path)
        rel=source.relative_to(base) if inside(source,base) else Path(source.name)
        dest=self.session/'recovered'/rel.parent/(rel.name+'__'+uuid.uuid4().hex[:8]); dest.mkdir(parents=True,exist_ok=False)
        # Destination is explicit; untrunc receives source and reference as read-only inputs.
        # Strict recovery first; retry with unknown-byte skipping only if needed.
        for i,reference in enumerate(references,1):
            for skip in (False,True):
                self.check_cancel()
                method=f'untrunc_ref{i}'+('_skip' if skip else '')
                target=dest/(method+'.mp4')
                candidate={'method':method,'reference':str(reference),'path':'','command_exit':None,'validation':'','duration_s':None,'frames':0,'note':''}
                rec.candidates.append(candidate)
                self.emit('detail',f'Reference recovery: {source.name} / {Path(reference).name} / {method}')
                cmd=[self.untrunc,'-n']+(['-s'] if skip else [])+['-dst',str(target),str(reference),str(source)]
                try:
                    rc,stdout,err,_=self.run(cmd,rec,method); candidate['command_exit']=rc
                    if not target.is_file() or not target.stat().st_size:
                        target.unlink(missing_ok=True); candidate['note']=compact(err or 'No recovery output'); continue
                    # Validate the candidate fully, even when original scan was quick.
                    val=self.diagnose(target,mode='deep'); rec.logs.extend(val.logs)
                    candidate.update(validation=val.status,duration_s=val.duration_s,frames=val.frames,note=compact('; '.join(x for x in [err,val.note] if x)))
                    if val.video_count and (val.frames or val.status=='OK'):
                        candidate['path']=str(target)
                        # Missing metadata means original duration/track count is unknown.
                        candidate['quality']='UNCERTAIN' if val.status=='OK' else 'UNVERIFIED'
                        if val.status=='OK' and not rc and target.stat().st_size>=.90*rec.size_bytes and 'premature end' not in (stdout+err).lower():
                            rec.repair_status='UNCERTAIN'; rec.method=method; rec.recovered_path=str(target); rec.recovered_duration_s=val.duration_s
                            rec.note=compact(rec.note+' | Reference recovery decoded successfully; original completeness unknown. Verify playback and sync.')
                            return
                    else: target.unlink(missing_ok=True)
                except Cancelled:
                    target.unlink(missing_ok=True); rec.repair_status='CANCELLED'; raise
                except OSError as e: candidate['note']=str(e)
        usable=[c for c in rec.candidates if c.get('path')]
        if usable:
            best=max(usable,key=lambda c:(c.get('quality')=='UNCERTAIN',c.get('duration_s') or 0,c.get('frames') or 0))
            rec.repair_status=best['quality']; rec.method=best['method']; rec.recovered_path=best['path']; rec.recovered_duration_s=best['duration_s']
        else: rec.repair_status='FAILED'; rec.note=compact(rec.note+' | Reference recovery attempts failed; see logs and try a different matching recording.')

    def repair(self,rec,base,allow_encode=True,references=()):
        self.check_cancel()
        if rec.status=='MOOV_MISSING': self.repair_reference(rec,base,references); return
        if rec.status not in {'SUSPECT','UNREADABLE'}: rec.repair_status='SKIPPED'; return
        source=Path(rec.path)
        rel=source.relative_to(base) if inside(source,base) else Path(source.name)
        # Include the original extension in the folder name to avoid collisions.
        dest=self.session/'recovered'/rel.parent/(rel.name+'__'+uuid.uuid4().hex[:8]); dest.mkdir(parents=True,exist_ok=False)
        opts=[('remux_mp4','.mp4',['-c','copy','-movflags','+faststart']),('remux_mkv','.mkv',['-c','copy'])]
        if allow_encode: opts.append(('salvage_h264','.mp4',['-c:v','libx264','-preset','fast','-crf','20','-pix_fmt','yuv420p','-c:a','aac','-b:a','192k','-movflags','+faststart']))
        for method,ext,codec in opts:
            self.check_cancel(); self.emit('detail',f'Repair: {source.name} / {method}')
            target=dest/(method+ext)
            # Re-encoding can skip corrupt packets. Create only new output files.
            args=[self.ffmpeg,'-hide_banner','-nostdin','-n','-v','error','-nostats','-progress','pipe:1','-protocol_whitelist','file,pipe','-fflags','+genpts+discardcorrupt','-err_detect','ignore_err','-i',str(source),'-map','0:V','-map','0:a?','-map_metadata','0','-map_chapters','0','-fps_mode','passthrough']+codec+['-avoid_negative_ts','make_zero',str(target)]
            candidate={'method':method,'path':'','command_exit':None,'validation':'','duration_s':None,'frames':0,'note':''}; rec.candidates.append(candidate)
            try:
                rc,_,err,_=self.run(args,rec,method,duration=rec.duration_s); candidate['command_exit']=rc
                if not target.is_file() or not target.stat().st_size:
                    target.unlink(missing_ok=True); candidate['note']=compact(err or 'No output'); continue
                val=self.diagnose(target,False); rec.logs.extend(val.logs)
                candidate.update(validation=val.status,duration_s=val.duration_s,frames=val.frames,note=compact('; '.join(x for x in [err,val.note] if x)))
                if val.status=='OK' or val.frames>0 or val.video_count>0:
                    candidate['path']=str(target)
                    loss=duration_loss(rec.duration_s,val.duration_s,repair=True)
                    longer=duration_loss(val.duration_s,rec.duration_s,repair=True)
                    track_loss=val.video_count<rec.video_count or val.audio_count<rec.audio_count
                    if val.status=='OK' and not rc and rec.duration_s is not None and val.duration_s is not None and rec.video_count and not loss and not longer and not track_loss:
                        candidate['quality']='VERIFIED'; break
                    candidate['quality']='UNCERTAIN' if val.status=='OK' else 'UNVERIFIED'
                    if loss: candidate['note']+=' | Shorter than reported source duration'
                    if longer: candidate['note']+=' | Longer than reported source duration (check timestamps)'
                    if track_loss: candidate['note']+=' | Fewer video/audio streams'
                else: target.unlink(missing_ok=True)
            except Cancelled:
                # Remove only the unfinished generated file on cancellation. Keep the source and earlier candidates.
                target.unlink(missing_ok=True); rec.repair_status='CANCELLED'; raise
            except OSError as e:
                candidate['note']=str(e)
                if target.is_file(): candidate['path']=str(target); candidate['quality']='UNVERIFIED'
        usable=[c for c in rec.candidates if c.get('path')]
        if usable:
            rank={'VERIFIED':3,'UNCERTAIN':2,'UNVERIFIED':1}
            best=max(usable,key=lambda c:(rank.get(c.get('quality'),0),c.get('duration_s') or 0,c.get('frames',0)))
            rec.repair_status=best.get('quality','UNVERIFIED'); rec.method=best['method']; rec.recovered_path=best['path']; rec.recovered_duration_s=best['duration_s']
        else: rec.repair_status='FAILED'


def progress(s):
    frames=0; sec=None
    for ln in s.splitlines():
        k,sep,v=ln.partition('=')
        if not sep: continue
        if k=='frame':
            try: frames=max(frames,int(v.strip()))
            except ValueError: pass
        elif k=='out_time_us':
            n=number(v)
            if n is not None and n>=0: sec=max(sec or 0,n/1000000)
    return frames,sec

def duration_loss(orig,new,repair=False):
    # Duration comparison is a heuristic, not proof of completeness. Use stricter recovery tolerance.
    if orig is None or new is None: return False
    tolerance=max(.25,min(2.0,orig*.005)) if repair else max(.5,min(5.0,orig*.01))
    return orig-new>tolerance

def is_tool_error(s): return any(x in s.lower() for x in IO_TERMS+TOOL_TERMS)
def compact(s): return ' | '.join(s.splitlines())[:1800]


def atomic_text(path,txt,encoding='utf-8'):
    tmp=path.with_suffix(path.suffix+'.tmp'); tmp.write_text(txt,encoding=encoding); tmp.replace(path)

def write_reports(session,records,meta):
    rows=[asdict(r) for r in records]
    atomic_text(session/'report.json',json.dumps({'session':meta,'files':rows},ensure_ascii=False,indent=2))
    fields=list(Record.__dataclass_fields__)
    tmp=session/'report.csv.tmp'
    # Mitigate spreadsheet formula injection by prefixing potentially formula-like text with an apostrophe.
    def safe(v):
        if isinstance(v,(list,dict)): v=json.dumps(v,ensure_ascii=False)
        if isinstance(v,str) and v.lstrip().startswith(('=','+','-','@')): return "'"+v
        return v
    with tmp.open('w',encoding='utf-8-sig',newline='') as f:
        w=csv.DictWriter(f,fieldnames=fields); w.writeheader()
        for row in rows: w.writerow({k:safe(v) for k,v in row.items()})
    tmp.replace(session/'report.csv')
    counts={k:sum(r.status==k for r in records) for k in LABELS}
    lines=['VIDEO RECOVERY TOOLKIT '+VERSION,'Source media are not modified or deleted. FFmpeg checks do not guarantee complete recovery.',json.dumps(meta,ensure_ascii=False,indent=2),'','[Diagnosis summary]']
    lines += [f'{LABELS[k]} ({k}): {v}' for k,v in counts.items() if v]
    for r in records:
        lines.extend(['','='*70,r.path,f'{LABELS.get(r.status,r.status)} | {r.size_bytes:,} bytes | duration={r.duration_s} s | decoded={r.decoded_s} s | frames={r.frames}',f'Video: {r.video} | Audio: {r.audio}',f'MP4 boxes: {r.boxes}',r.note,f'Repair: {REPAIR_LABELS.get(r.repair_status,r.repair_status)} | {r.method} | {r.recovered_path}',f'Recovered duration: {r.recovered_duration_s}',f'Candidates: {json.dumps(r.candidates,ensure_ascii=False)}',f'Logs: {", ".join(r.logs)}'])
    atomic_text(session/'report.txt','\n'.join(lines)+'\n',encoding='utf-8-sig')


def find_untrunc(explicit=None):
    name='untrunc.exe' if os.name=='nt' else 'untrunc'
    if explicit:
        p=Path(explicit).expanduser().resolve()
        if p.is_dir(): p=p/name
        if not p.is_file(): raise ValueError(f'Untrunc executable not found: {p}')
        return str(p)
    paths=[Path(__file__).resolve().parent/name]
    local=os.environ.get('LOCALAPPDATA')
    if local: paths.append(Path(local)/'VideoRecoveryToolkit'/'tools'/'untrunc'/name)
    return next((str(p) for p in paths if p.is_file()),None) or shutil.which(name)


def reference_candidates(rec,records,explicit=None,auto=False,limit=2):
    if explicit:
        return [explicit] if Path(explicit).resolve()!=Path(rec.path).resolve() else []
    if not auto: return []
    # Only same-directory, same-container candidates. Temporal proximity is a heuristic, not a match guarantee.
    p=Path(rec.path)
    pool=[r for r in records if r.path!=rec.path and Path(r.path).parent==p.parent and Path(r.path).suffix.lower()==p.suffix.lower() and r.status in {'OK','PROBE_OK','SAMPLE_OK','PACKET_OK'} and r.video_count]
    def distance(r):
        q=Path(r.path)
        try:
            a=dt.datetime.strptime(p.stem[:19],'%Y-%m-%d %H-%M-%S')
            b=dt.datetime.strptime(q.stem[:19],'%Y-%m-%d %H-%M-%S')
            delta=abs((a-b).total_seconds())
        except ValueError:
            try: delta=abs(p.stat().st_mtime-q.stat().st_mtime)
            except OSError: delta=float('inf')
        return (delta,r.duration_s or float('inf'),r.path)
    return list(dict.fromkeys(r.path for r in sorted(pool,key=distance)))[:limit]


def execute(root,output,recursive,quick,repair,allow_encode,ffdir,cancel,emit=lambda *a:None,selected=None,scan_mode=None,untrunc=None,reference=None,auto_reference=False,reference_records=None):
    root=Path(root).expanduser().resolve(); output=Path(output).expanduser().resolve()
    if not root.exists(): raise ValueError(f'Source path not found: {root}')
    if root.is_dir() and output==root: raise ValueError('Choose an output directory different from the source directory.')
    ffmpeg,ffprobe=find_tools(ffdir)
    untrunc=find_untrunc(untrunc)
    mode=scan_mode or ('quick' if quick else 'deep')
    if reference:
        reference=str(Path(reference).expanduser().resolve())
        if not Path(reference).is_file(): raise ValueError('Reference video does not exist.')
    output.mkdir(parents=True,exist_ok=True)
    session=output/(dt.datetime.now().strftime('run_%Y%m%d_%H%M%S')+'_'+uuid.uuid4().hex[:8]); session.mkdir()
    records=[]; meta={'version':VERSION,'started':now(),'root':str(root),'output':str(session),'recursive':recursive,'mode':mode,'repair_enabled':repair,'untrunc':untrunc,'reference':reference,'auto_reference':auto_reference,'reencode_enabled':allow_encode,'ffmpeg':ffmpeg,'ffprobe':ffprobe,'state':'running','discovery_warnings':[]}
    engine=Engine(ffmpeg,ffprobe,session,cancel,emit,untrunc)
    emit('session',str(session)); base=root if root.is_dir() else root.parent
    try:
        files=discover(root,recursive,output,selected,lambda s:meta['discovery_warnings'].append(s),engine.check_cancel)
        meta['discovered']=len(files); write_reports(session,records,meta)
        for i,path in enumerate(files,1):
            engine.check_cancel(); emit('progress',(i-1,len(files),str(path)))
            try: rec=engine.diagnose(path,mode=mode)
            except Cancelled:
                rec=Record(str(path),status='CANCELLED',note='Scan cancelled by user'); records.append(rec); emit('record',rec); raise
            if selected is not None and rec.status=='PROBE_OK':
                prior=next((r for r in (reference_records or []) if r.path==rec.path and r.status=='SUSPECT'),None)
                if prior: rec.status='SUSPECT'; rec.note=compact('Earlier scan detected damage: '+prior.note+' | '+rec.note)
            records.append(rec)
            emit('record',rec); emit('progress',(i,len(files),str(path)))
            write_reports(session,records,meta)
        if repair:
            targets=[r for r in records if r.status in {'SUSPECT','UNREADABLE','MOOV_MISSING'}]
            pool=list(records)+list(reference_records or [])
            for i,rec in enumerate(targets,1):
                engine.check_cancel(); emit('progress',(i-1,len(targets),'Repair: '+rec.path))
                refs=reference_candidates(rec,pool,reference,auto_reference)
                try: engine.repair(rec,base,allow_encode,refs)
                except Cancelled:
                    rec.repair_status='CANCELLED'; emit('record',rec); raise
                except (OSError,RuntimeError) as e:
                    rec.repair_status='FAILED'; rec.note=compact(rec.note+' | Repair error: '+str(e))
                emit('record',rec); emit('progress',(i,len(targets),'Repair: '+rec.path)); write_reports(session,records,meta)
        meta['state']='complete'
    except Cancelled: meta['state']='cancelled'
    except Exception as e: meta['state']='failed'; meta['error']=str(e); raise
    finally:
        meta['finished']=now(); meta['processed']=len(records); write_reports(session,records,meta)
    return session,records,meta


def default_output(root):
    p=Path(root).expanduser(); return str((p if p.is_dir() else p.parent)/'_VideoRecovery')


def cli(args):
    cancel=threading.Event()
    import signal
    def stop(*_): cancel.set(); print('\nCancellation requested: saving reports before exit.',flush=True)
    signal.signal(signal.SIGINT,stop)
    def emit(kind,val):
        if kind=='progress': print(f'[{val[0]}/{val[1]}] {val[2]}',flush=True)
        elif kind=='record': print(f'  {val.status} / {val.repair_status or "-"} / {val.note[:220]}',flush=True)
        elif kind=='session': print('Session:',val,flush=True)
    try:
        session,records,meta=execute(args.path,args.output or default_output(args.path),args.recursive,args.quick,args.repair,not args.no_reencode,args.ffmpeg_dir,cancel,emit,scan_mode=args.scan_mode,untrunc=args.untrunc,reference=args.reference,auto_reference=args.auto_reference)
        print(f'\n{meta["state"]} | {len(records)} files | {session / "report.txt"}')
        return 130 if cancel.is_set() else 2 if any(r.status not in {'OK','PROBE_OK','SAMPLE_OK','PACKET_OK'} and r.repair_status!='VERIFIED' for r in records) else 0
    except Exception as e: print(f'ERROR: {e}',file=sys.stderr); return 1


def gui(args):
    import tkinter as tk
    from tkinter import ttk, filedialog, messagebox
    window=tk.Tk(); window.title(f'Video Recovery Toolkit {VERSION}'); window.geometry('1260x820'); window.minsize(840,520)
    window.columnconfigure(0,weight=1); window.rowconfigure(2,weight=1)
    events=queue.Queue(); cancel=threading.Event(); state={'busy':False,'session':'','records':{},'closing':False}
    default=str(Path.home()/'Videos') if (Path.home()/'Videos').is_dir() else str(Path.home())
    rootvar=tk.StringVar(value=args.path or default); outvar=tk.StringVar(value=args.output or default_output(rootvar.get())); ffvar=tk.StringVar(value=args.ffmpeg_dir or '')
    recvar=tk.BooleanVar(value=args.recursive); encvar=tk.BooleanVar(value=not args.no_reencode)
    mode_labels={'quick':'Quick scan','sample':'Sample scan','packet':'Packet scan','deep':'Deep scan'}
    modevar=tk.StringVar(value=mode_labels[args.scan_mode or 'quick'])
    repairvar=tk.BooleanVar(value=True)
    autorefv=tk.BooleanVar(value=True)
    refvar=tk.StringVar(value=args.reference or '')
    unvar=tk.StringVar(value=args.untrunc or find_untrunc() or '')
    top=ttk.Frame(window,padding=12); top.grid(row=0,column=0,sticky='ew'); top.columnconfigure(1,weight=1)
    ttk.Label(top,text='VIDEO RECOVERY TOOLKIT',font=('Segoe UI',17,'bold')).grid(row=0,column=0,columnspan=4,sticky='w',pady=(0,8))
    ttk.Label(top,text='Source files are not changed. Scanning and repair run locally with FFmpeg.').grid(row=1,column=0,columnspan=4,sticky='w',pady=(0,8))
    def choose(kind):
        if kind=='source': p=filedialog.askdirectory(title='Select a source folder'); var=rootvar
        elif kind=='file': p=filedialog.askopenfilename(title='Select a video file'); var=rootvar
        elif kind=='out': p=filedialog.askdirectory(title='Select an output folder'); var=outvar
        elif kind=='ref': p=filedialog.askopenfilename(title='Select a healthy recording made with matching settings'); var=refvar
        elif kind=='un': p=filedialog.askopenfilename(title='Select untrunc executable'); var=unvar
        else: p=filedialog.askdirectory(title='Select the FFmpeg / FFprobe bin folder'); var=ffvar
        if p:
            var.set(p)
            if kind in ('source','file'): outvar.set(default_output(p))
    controls=[]
    for row,label,var,kind in [(2,'Source path',rootvar,'source'),(3,'Output folder',outvar,'out'),(4,'FFmpeg folder (optional)',ffvar,'ff'),(5,'Untrunc executable',unvar,'un'),(6,'Matching reference (optional)',refvar,'ref')]:
        ttk.Label(top,text=label).grid(row=row,column=0,sticky='w',padx=(0,10),pady=3)
        entry=ttk.Entry(top,textvariable=var); entry.grid(row=row,column=1,sticky='ew',pady=3); controls.append(entry)
        b=ttk.Button(top,text='Browse file' if kind in ('un','ref') else 'Browse folder',command=lambda k=kind:choose(k)); b.grid(row=row,column=2,padx=5); controls.append(b)
    b=ttk.Button(top,text='Browse file',command=lambda:choose('file')); b.grid(row=2,column=3); controls.append(b)
    opts=ttk.Frame(top); opts.grid(row=7,column=0,columnspan=4,sticky='ew',pady=8)
    cb=ttk.Checkbutton(opts,text='Include subfolders',variable=recvar); cb.pack(side='left',padx=(0,15)); controls.append(cb)
    ttk.Label(opts,text='Scan mode:').pack(side='left')
    mode=ttk.Combobox(opts,textvariable=modevar,values=list(mode_labels.values()),state='readonly',width=20); mode.pack(side='left',padx=5); controls.append(mode)
    cb=ttk.Checkbutton(opts,text='Allow re-encoding if needed',variable=encvar); cb.pack(side='left',padx=15); controls.append(cb)
    opts2=ttk.Frame(top); opts2.grid(row=8,column=0,columnspan=4,sticky='ew',pady=(0,8))
    cb=ttk.Checkbutton(opts2,text='Automatically repair detected damage',variable=repairvar); cb.pack(side='left',padx=(0,12)); controls.append(cb)
    cb=ttk.Checkbutton(opts2,text='Try nearby healthy recordings as references',variable=autorefv); cb.pack(side='left'); controls.append(cb)
    ttk.Label(top,text='Quick checks metadata only. Sample checks short windows. Packet reads compressed streams. Deep decodes every frame.').grid(row=9,column=0,columnspan=4,sticky='w')
    actions=ttk.Frame(window,padding=(12,0,12,8)); actions.grid(row=1,column=0,sticky='ew')
    status=tk.StringVar(value='Ready — choose a source and start a scan.'); detail=tk.StringVar(value='')
    bar=ttk.Progressbar(actions,mode='determinate'); bar.pack(side='bottom',fill='x',pady=(8,0))
    panel=ttk.Frame(window,padding=(12,0,12,0)); panel.grid(row=2,column=0,sticky='nsew'); panel.columnconfigure(0,weight=1); panel.rowconfigure(0,weight=1)
    cols=('file','status','size','duration','video','repair','note')
    tree=ttk.Treeview(panel,columns=cols,show='headings',selectmode='extended')
    for key,title,width in [('file','Source file',240),('status','Diagnosis',175),('size','Size (MiB)',85),('duration','Duration (s)',95),('video','Video codec',155),('repair','Repair',220),('note','Details',340)]:
        tree.heading(key,text=title); tree.column(key,width=width,minwidth=70,stretch=key in ('file','note'))
    tree.grid(row=0,column=0,sticky='nsew'); y=ttk.Scrollbar(panel,orient='vertical',command=tree.yview); y.grid(row=0,column=1,sticky='ns'); x=ttk.Scrollbar(panel,orient='horizontal',command=tree.xview); x.grid(row=1,column=0,sticky='ew'); tree.configure(yscrollcommand=y.set,xscrollcommand=x.set)
    tree.tag_configure('OK',foreground='#20723a'); tree.tag_configure('PROBE_OK',foreground='#466b91'); tree.tag_configure('SUSPECT',foreground='#a26811'); tree.tag_configure('UNREADABLE',foreground='#b22a2a'); tree.tag_configure('MOOV_MISSING',foreground='#b22a2a')
    bottom=ttk.Frame(window,padding=12); bottom.grid(row=3,column=0,sticky='ew'); ttk.Label(bottom,textvariable=status,wraplength=1050).pack(anchor='w'); ttk.Label(bottom,textvariable=detail,wraplength=1050).pack(anchor='w')
    def open_session():
        p=state['session']
        if not p: return
        try:
            if os.name=='nt': os.startfile(p)
            elif sys.platform=='darwin': subprocess.Popen(['open',p])
            else: subprocess.Popen(['xdg-open',p])
        except OSError as e: messagebox.showerror('Error',str(e))
    def show_record(_=None):
        ids=tree.selection()
        if not ids:return
        r=state['records'].get(ids[0]);
        if not r:return
        w=tk.Toplevel(window); w.title('File details — '+Path(r.path).name); w.geometry('850x520')
        t=tk.Text(w,wrap='word'); t.pack(fill='both',expand=True); t.insert('1.0',json.dumps(asdict(r),ensure_ascii=False,indent=2)); t.configure(state='disabled')
    tree.bind('<Double-1>',show_record)
    def set_busy(busy):
        state['busy']=busy
        for c in controls: c.configure(state='disabled' if busy else ('readonly' if c is mode else 'normal'))
        stopbtn.configure(state='normal' if busy else 'disabled'); openbtn.configure(state='normal' if state['session'] else 'disabled')
    def start(selected_mode=False):
        if state['busy']:return
        root=rootvar.get().strip().strip('"'); output=outvar.get().strip().strip('"') or default_output(root); ffdir=ffvar.get().strip().strip('"') or None
        if not root or not Path(root).exists(): messagebox.showerror('Invalid path','Select an existing source file or folder.'); return
        try: find_tools(ffdir)
        except RuntimeError as e: messagebox.showerror('FFmpeg not found',str(e)); return
        selected=None
        if selected_mode:
            selected=[state['records'][i].path for i in tree.selection() if i in state['records']]
            if not selected: messagebox.showinfo('Repair selection','Select the rows to repair.');return
        isrepair=selected_mode or repairvar.get(); scanmode=next(k for k,v in mode_labels.items() if v==modevar.get()); quick=scanmode=='quick'
        if selected_mode: scanmode='quick'; quick=True
        auto,ref,un=autorefv.get(),refvar.get().strip() or None,unvar.get().strip() or None
        if isrepair and not messagebox.askyesno('Confirm repair','Scan, then repair detected damage. Nearby reference selection is a heuristic, not proof of matching settings.\nSources are unchanged; additional disk space is required. Continue?'):return
        recursive,allow=recvar.get(),encvar.get()
        previous_records=list(state['records'].values()) if selected_mode else []
        if not selected_mode:
            if tree.get_children(): tree.delete(*tree.get_children())
            state['records'].clear()
        state['session']=''; cancel.clear(); set_busy(True); bar.configure(value=0,maximum=1); status.set('Discovering files…'); detail.set('')
        def worker():
            try:
                result=execute(root,output,recursive,quick,isrepair,allow,ffdir,cancel,lambda k,v:events.put((k,v)),selected,scan_mode=scanmode,untrunc=un,reference=ref,auto_reference=auto,reference_records=previous_records)
                events.put(('done',result))
            except Exception as e: events.put(('error',str(e)))
        threading.Thread(target=worker,daemon=True).start()
    def stop(): cancel.set(); detail.set('Cancellation requested — stopping FFmpeg and saving reports.')
    b=ttk.Button(actions,text='Start scan',command=start); b.pack(side='left',padx=(0,6)); controls.append(b)
    b=ttk.Button(actions,text='Repair selected',command=lambda:start(True)); b.pack(side='left',padx=6); controls.append(b)
    stopbtn=ttk.Button(actions,text='Cancel',command=stop,state='disabled'); stopbtn.pack(side='left',padx=6)
    openbtn=ttk.Button(actions,text='Open results',command=open_session,state='disabled'); openbtn.pack(side='left',padx=6)
    def close():
        if state['busy']:
            if messagebox.askyesno('Exit','Cancel the current job, save reports, and exit?'):
                state['closing']=True; stop()
        else:window.destroy()
    window.protocol('WM_DELETE_WINDOW',close)
    def poll():
        try:
            while True:
                kind,val=events.get_nowait()
                if kind=='session':state['session']=val; openbtn.configure(state='normal')
                elif kind=='progress':
                    done,total,path=val; bar.configure(maximum=max(1,total),value=done); status.set(f'{done}/{total}  |  {path}')
                elif kind=='detail':detail.set(val)
                elif kind=='record':
                    r=val; values=(Path(r.path).name,LABELS.get(r.status,r.status),f'{r.size_bytes/1048576:.1f}',f'{r.duration_s:.2f}' if r.duration_s is not None else '—',r.video,REPAIR_LABELS.get(r.repair_status,r.repair_status),r.note[:250])
                    iid=next((k for k,v in state['records'].items() if v.path==r.path),None)
                    if iid: tree.item(iid,values=values,tags=(r.status,))
                    else: iid=tree.insert('','end',values=values,tags=(r.status,))
                    state['records'][iid]=r; tree.see(iid)
                elif kind=='done':
                    session,records,meta=val; set_busy(False); status.set(f'{"Complete" if meta["state"]=="complete" else "Cancelled"} — {len(records)}/{meta.get("discovered",0)} files | Deep scan passed: {sum(r.status=="OK" for r in records)} | Recovered file passed: {sum(r.repair_status=="VERIFIED" for r in records)}'); detail.set(str(session));
                    if state['closing']:window.destroy();return
                elif kind=='error':
                    set_busy(False); status.set('Error: '+val); messagebox.showerror('Execution error',val)
                    if state['closing']:window.destroy();return
        except queue.Empty:pass
        window.after(120,poll)
    window.after(120,poll); window.mainloop(); return 0


def main():
    parser=argparse.ArgumentParser(description='Video Recovery Toolkit — Diagnosis and non-destructive recovery')
    parser.add_argument('path',nargs='?',help='Video file or directory. Omit to open the GUI.')
    parser.add_argument('--gui',action='store_true',help='Open the GUI')
    parser.add_argument('-r','--recursive',action='store_true',help='Include subfolders')
    parser.add_argument('-o','--output',help='Output directory')
    parser.add_argument('--ffmpeg-dir',help='Directory containing ffmpeg and ffprobe, or its parent')
    parser.add_argument('--quick',action='store_true',help='Alias for --scan-mode quick')
    parser.add_argument('--scan-mode',choices=['quick','sample','packet','deep'],help='CLI default: deep; GUI default: quick')
    parser.add_argument('--repair',action='store_true',help='Scan all files, then repair detected damage')
    parser.add_argument('--untrunc',help='Path to anthwlock untrunc executable')
    parser.add_argument('--reference',help='Known healthy recording made using matching settings')
    parser.add_argument('--auto-reference',action='store_true',help='Try up to two nearby healthy same-directory recordings as reference candidates')
    parser.add_argument('--no-reencode',action='store_true',help='Use remux only')
    parser.add_argument('--version',action='version',version=VERSION)
    args=parser.parse_args()
    if args.quick or (args.repair and not args.scan_mode): args.scan_mode='quick'
    if args.gui or not args.path:
        try:return gui(args)
        except Exception as e: print(f'GUI ERROR: {e}',file=sys.stderr); return 1
    return cli(args)

if __name__=='__main__': sys.exit(main())
