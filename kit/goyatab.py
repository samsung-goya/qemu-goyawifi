#!/usr/bin/env python3
"""goyatab.py - point-and-click front end for the emulated Galaxy Tab 3 Lite
(SM-T110, "goyawifi") in QEMU.

Run it with no arguments for the window, or use the same steps from a
terminal:

  goyatab.py new     TABLET.img [--dumps DIR] [--boot boot.img] [--recovery rec.img]
  goyatab.py odin    TABLET.img PACKAGE.tar[.md5] ...
  goyatab.py install TABLET.img ROM.zip [--no-wipe] [--no-emufix]
  goyatab.py fix     TABLET.img
  goyatab.py run     TABLET.img [--mode normal|recovery] [--chain sboot|fake]

Everything is plain Python 3 (Tk ships with the python.org Windows and macOS
installers; on Linux install python3-tk).  The heavy lifting is done by
goyaflash.py (image building) and qemu-system-arm with the goyawifi machine.
"""

import argparse
import os
import queue
import shutil
import socket
import subprocess
import sys
import threading
import time
import json
import re

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import goyaflash  # noqa: E402

WIN = os.name == 'nt'
EXE = '.exe' if WIN else ''

# names of the files dumped from a real tablet, as the PIT calls them
BOOTLOADER_FILES = ['timh.bin', 'obm.bin', 'DTim.Primary', 'DTim.Recovery',
                    'loke_1st.bin', 'loke_2nd.bin', 'param.lfs']


# ------------------------------------------------------------ locating things

def find_root():
    """The kit folder: the one holding qemu/, installer/ and tools/."""
    for d in (os.path.dirname(HERE), HERE):
        if os.path.isdir(os.path.join(d, 'installer')):
            return d
    return os.path.dirname(HERE)


ROOT = find_root()


def find_qemu():
    cands = [os.path.join(ROOT, 'qemu', 'qemu-system-arm' + EXE),
             os.path.join(ROOT, 'qemu', 'build', 'qemu-system-arm' + EXE)]
    for c in cands:
        if os.path.isfile(c):
            return c
    return shutil.which('qemu-system-arm') or cands[0]


def installer_files():
    d = os.path.join(ROOT, 'installer')
    return (os.path.join(d, 'zImage'), os.path.join(d, 'goyawifi.dtb'),
            os.path.join(d, 'goya-installer.cpio.gz'))


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


# ------------------------------------------------------------ quick boot
#
# The first Android boot takes minutes on an older PC.  After a boot, the
# running tablet can be "frozen" to disk (QEMU savevm) and later resumed in
# seconds, like the Android SDK emulator's Quick Boot.  savevm needs a qcow2
# disk, so the first save puts a qcow2 layer (TABLET.quickboot.qcow2) on top
# of the raw image; from then on the tablet runs from that layer.

QUICK_TAG = 'quickboot'


def quick_path(image):
    return os.path.splitext(image)[0] + '.quickboot.qcow2'


def quick_has_snapshot(image):
    """True when the qcow2 layer exists and holds at least one saved state."""
    q = quick_path(image)
    try:
        with open(q, 'rb') as f:
            hdr = f.read(64)
        return hdr[:4] == b'QFI\xfb' and int.from_bytes(hdr[60:64], 'big') > 0
    except OSError:
        return False


def qemu_log_path(image):
    return os.path.splitext(image)[0] + '-qemu.log'


def quick_discard(image, log=print, qemu=None):
    """Fold the qcow2 layer back into the raw image (keeping every change
    made since) and delete it, so tools that write the raw image directly
    stay consistent."""
    q = quick_path(image)
    if not os.path.exists(q):
        return
    qemu = qemu or find_qemu()
    port = free_port()
    log("merging the quick-boot layer back into the tablet image ...")
    p = subprocess.Popen([qemu, '-M', 'goyawifi,boot-chain=fake,audiodev=mute',
                          '-audiodev', 'none,id=mute', '-m', '1G', '-S',
                          '-drive', f'file={q},if=sd,index=0,format=qcow2,id=emmc',
                          '-display', 'none', '-monitor', 'none', '-serial', 'none',
                          '-qmp', f'tcp:127.0.0.1:{port},server=on,wait=off'],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         stdin=subprocess.DEVNULL, text=True, errors='replace')
    try:
        qmp = None
        for _ in range(100):
            if p.poll() is not None:
                raise RuntimeError("QEMU could not open the quick-boot layer: "
                                   + p.stdout.read().strip())
            try:
                qmp = QMP(port)
                qmp.cmd('query-status')
                break
            except OSError:
                qmp = None
                time.sleep(0.2)
        if not qmp:
            raise RuntimeError("QEMU did not answer")
        r = qmp.cmd('block-commit', device='emmc', **{'job-id': 'merge'})
        if 'error' in r:
            raise RuntimeError(r['error'].get('desc', r))
        while True:
            jobs = qmp.cmd('query-block-jobs').get('return', [])
            if not jobs:
                break
            if jobs[0].get('ready'):
                qmp.cmd('block-job-complete', device='merge')
            time.sleep(0.5)
        try:
            qmp.cmd('quit')
        except (OSError, ValueError):
            pass                # QEMU may hang up before it answers
    finally:
        try:
            p.wait(10)
        except subprocess.TimeoutExpired:
            p.kill()
    os.remove(q)
    log("quick-boot state removed (your data is kept in the tablet image)")


def quick_drop(image, log=print):
    """Delete the quick-boot layer outright (used before wiping/installing)."""
    q = quick_path(image)
    if os.path.exists(q):
        os.remove(q)
        log("old quick-boot state deleted")


def quick_save(qmp, image, log=print):
    """Freeze the running tablet into the quick-boot layer."""
    q = quick_path(image)
    blk = qmp.cmd('query-block').get('return', [])
    top = next((b for b in blk if b.get('device') == 'emmc'), None)
    if top and top['inserted']['image'].get('format') == 'raw':
        if os.path.exists(q):
            os.remove(q)
        r = qmp.cmd('blockdev-snapshot-sync', device='emmc',
                    **{'snapshot-file': q, 'format': 'qcow2'})
        if 'error' in r:
            raise RuntimeError(r['error'].get('desc', r))
    r = qmp.cmd('human-monitor-command', **{'command-line': f'savevm {QUICK_TAG}'})
    out = r.get('return', '') if isinstance(r, dict) else ''
    if 'error' in r or (out and 'Error' in out):
        raise RuntimeError(out or r)
    log(f"quick-boot state saved ({os.path.getsize(q) // 1048576} MB). "
        "Next time, Power on resumes from here in seconds.")


# ------------------------------------------------------------ the steps

def step_new(image, dumps=None, boot=None, recovery=None, pit=None, log=print):
    """Make a blank 8 GiB tablet eMMC and flash what we have onto it."""
    pit_raw = None
    if pit:
        pit_raw = open(pit, 'rb').read()
    elif dumps and os.path.isfile(os.path.join(dumps, 'GOYAwifi.pit')):
        pit_raw = open(os.path.join(dumps, 'GOYAwifi.pit'), 'rb').read()
    quick_drop(image, log)
    img = goyaflash.Image(image, create=True, pit=pit_raw or goyaflash.default_pit())
    img.write_gpt()
    img.write_pit()
    log(f"created {image} (8 GiB, only the used parts take disk space)")
    items = []
    if dumps:
        for n in BOOTLOADER_FILES:
            # accept any capitalisation (Windows users rename things)
            for f in os.listdir(dumps):
                if f.lower() == n.lower():
                    items.append((n, os.path.join(dumps, f)))
        missing = [n for n in BOOTLOADER_FILES if n not in [i[0] for i in items]]
        if missing:
            log("  not in the dump folder (the emulator will stand in for them): "
                + ", ".join(missing))
    if boot:
        items.append(('KERNEL', boot))
    if recovery:
        items.append(('RECOVERY', recovery))
    for name, path in items:
        p = img.part(name)
        with open(path, 'rb') as f:
            img.write_part(p, f)
    img.close()
    if dumps and any(n == 'param.lfs' for n, _ in items):
        set_bootmode(image, 'normal', log)
    if recovery:
        patch_twrp(image, log)
    # TWRP and Android can't mount all-zero partitions: give EFS, CACHE,
    # SYSTEM and USER an empty ext4 each (a quick boot of the installer)
    log("formatting the empty data partitions (EFS, CACHE, SYSTEM, USER) ...")
    try:
        step_install(image, None, steps=['blank'], log=log)
    except Exception as e:
        log(f"  could not format them now ({e}); "
            "run 'goyatab.py fix' later or format them in TWRP")


TWRP_RC = b"""
# goyawifi emulator: host PC keyboard (QEMU sends keys over UART2)
service goyainput /system/bin/goya-input
    user root
    group root input
    seclabel u:r:recovery:s0

on init
    start goyainput
"""


def patch_twrp(image, log=print):
    """Put the host-keyboard helper into the TWRP on RECOVERY, so typing on
    the PC keyboard works in recovery.  Safe to repeat; skips non-TWRP."""
    helper = os.path.join(ROOT, 'installer', 'goya-input')
    if not os.path.isfile(helper):
        log(f"  (no {helper}; TWRP keyboard not added)")
        return False
    img = goyaflash.Image(image)
    try:
        p = img.part('RECOVERY')
        size = img.part_bytes(p)
        data = img.read_user(p.start * goyaflash.SECTOR, size)
        if data[:8] != b'ANDROID!':
            log("  RECOVERY is empty; flash TWRP first")
            return False
        try:
            new = goyaflash.patch_bootimg_ramdisk(
                data, {'system/bin/goya-input': (0o100755, open(helper, 'rb').read())},
                append={'init.recovery.pxa988.rc': TWRP_RC},
                limit=size, require='twres')
        except ValueError as e:
            log(f"  recovery not patched for the keyboard: {e}")
            return False
        img.write_user(p.start * goyaflash.SECTOR, new + b'\0' * (-len(new) % goyaflash.SECTOR))
        log("  TWRP: host keyboard helper added")
        return True
    finally:
        img.close()


def step_fix(image, qemu=None, log=print, proc_cb=None, bootanim=True):
    """Format still-empty partitions and (re)apply the emulator fixes (software
    rendering, colours, host keyboard) to an installed CyanogenMod."""
    patch_twrp(image, log)
    step_install(image, None, steps=['blank', 'emufix'], qemu=qemu, log=log,
                 proc_cb=proc_cb, bootanim=bootanim)


def set_bootmode(image, mode, log=print):
    """S-Boot boots RECOVERY when PARAM says so (left over from a real tablet's
    'reboot recovery'); make the next start a normal or a recovery boot."""
    img = goyaflash.Image(image)
    p = img.part('PARAM')
    size = min(img.part_bytes(p), 4 * 1024 * 1024)
    data = bytearray(img.read_user(p.start * goyaflash.SECTOR, size))
    files = goyaflash.j4fs_files(data)
    name = 'samsung_bootmode_setting.inf'
    if name in files:
        o, _ = files[name]
        val = {'normal': 0, 'recovery': 0x01000000}[mode]
        img.write_user(p.start * goyaflash.SECTOR + o, val.to_bytes(4, 'little'))
        log(f"  PARAM boot mode: {mode}")
    img.close()


def step_odin(image, packages, log=print):
    quick_discard(image, log)

    class A:
        pass
    a = A()
    a.image = image
    a.packages = packages
    old = sys.stdout
    try:
        sys.stdout = _LogWriter(log)
        goyaflash.cmd_odin(a)
    finally:
        sys.stdout = old


class _LogWriter:
    def __init__(self, log):
        self.log = log
        self.buf = ''

    def write(self, s):
        self.buf += s
        while '\n' in self.buf:
            line, self.buf = self.buf.split('\n', 1)
            self.log(line)

    def flush(self):
        pass


# all-zero writes (Android's first-boot ext4 init, wipes) become holes in
# the image file instead of gigabytes of zeros
SPARSE = 'discard=unmap,detect-zeroes=unmap'


def step_install(image, zipfile, wipe=True, emufix=True, qemu=None, log=print,
                 proc_cb=None, steps=None, bootanim=True):
    """Install a recovery-flashable ROM .zip the way TWRP would: boot a small
    Linux installer in the emulator, which runs the zip's own update-binary
    from an emulated microSD card."""
    qemu = qemu or find_qemu()
    kernel, dtb, initrd = installer_files()
    for f in (qemu, kernel, dtb, initrd):
        if not os.path.isfile(f):
            raise RuntimeError(f"missing {f}")
    quick_drop(image, log)
    sd = os.path.splitext(image)[0] + '-sdcard.img'
    serlog = os.path.splitext(image)[0] + '-install.log'
    if zipfile:
        log(f"making microSD image {os.path.basename(sd)} with {os.path.basename(zipfile)}")
        goyaflash.make_sdcard(sd, [zipfile])
        zname = os.path.basename(zipfile)
    else:
        goyaflash.make_sdcard(sd, [])
        zname = ''
    if steps is None:
        steps = ((['wipe'] if wipe else []) + ['efs', 'blank', 'zip']
                 + (['emufix'] if emufix else []))
    # the installer has no use for sound: keep the host audio device closed
    cmd = [qemu, '-M', 'goyawifi,boot-chain=off,audiodev=mute', '-m', '1G',
           '-audiodev', 'none,id=mute',
           '-kernel', kernel, '-dtb', dtb, '-initrd', initrd,
           '-drive', f'file={image},if=sd,index=0,format=raw,{SPARSE}',
           '-drive', f'file={sd},if=sd,index=1,format=raw',
           '-append', f'console=ttyS0,115200 quiet hung_task_panic=0 softlockup_panic=0 goya.do={",".join(steps)} goya.zip={zname} goya.bootanim={int(bool(bootanim))}',
           '-display', 'none', '-serial', f'file:{serlog}', '-monitor', 'none',
           '-no-reboot']
    cmd += os.environ.get('GOYA_QEMU_EXTRA', '').split()
    log("starting the installer" + (" (takes 3-10 minutes, mostly copying /system)"
                                     if 'zip' in steps else "") + " ...")
    # the guest console goes to a file (works the same on Windows and Linux)
    open(serlog, 'w').close()
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         stdin=subprocess.DEVNULL, text=True, errors='replace')
    if proc_cb:
        proc_cb(p)
    qemu_out = []

    def read_qemu():
        for l in p.stdout:
            l = l.rstrip()
            if l:
                qemu_out.append(l)
                log("  qemu: " + l)
    reader = threading.Thread(target=read_qemu, daemon=True)
    reader.start()
    ok = False
    pos = 0
    buf = ''
    while True:
        done = p.poll() is not None
        with open(serlog, 'rb') as f:
            f.seek(pos)
            chunk = f.read().decode('utf-8', 'replace')
            pos = f.tell()
        buf += chunk
        while '\n' in buf:
            line, buf = buf.split('\n', 1)
            line = line.rstrip('\r ')
            if not line or re.match(r'^\[\s*\d+\.\d+\]', line):
                continue            # kernel chatter
            if 'GOYA-INSTALL-OK' in line:
                ok = True
                continue
            log("  " + line)
        if done:
            break
        time.sleep(0.5)
    rc = p.wait()
    reader.join(5)
    if not ok:
        hint = {0xC0000135: "a DLL is missing next to qemu-system-arm.exe",
                0xC0000005: "QEMU crashed",
                0xC000007B: "a 32-bit DLL was picked up instead of the bundled 64-bit one"}
        code = rc & 0xFFFFFFFF
        msg = f"the installer did not finish (QEMU exit code {rc}"
        if code in hint:
            msg += f" = {code:#x}: {hint[code]}"
        msg += f"). Guest console log: {serlog}"
        if not qemu_out and os.path.getsize(serlog) == 0:
            msg += ". QEMU printed nothing: run it by hand to see why: " + subprocess.list2cmdline(cmd)
        raise RuntimeError(msg)
    set_bootmode(image, 'normal', log)
    log("ROM installed." if 'zip' in steps else "done.")


def qemu_command(image, mode='normal', chain='sboot', qemu=None, ram='1G',
                 portrait=True, qmp_port=None, sdcard=None, extra=None,
                 quick=True, audio=True, gps=None):
    qemu = qemu or find_qemu()
    layer = os.path.exists(quick_path(image))
    if mode == 'recovery':
        # TWRP's 4.19 kernel needs a memory-map fix-up that the emulator
        # applies only when it loads the kernel itself, so recovery skips
        # S-Boot (the recovery key combo is held for the fake bootloader)
        chain = 'fake'
    mach = f'goyawifi,boot-chain={chain}'
    if mode != 'normal':
        mach += f',power-on={mode}'
    if not portrait:
        mach += ',portrait=off'
    if not audio:
        mach += ',audiodev=mute'
    if gps:
        mach += ',gps=' + gps.replace(',', ',,')
    disk = (f'file={quick_path(image)},format=qcow2' if layer
            else f'file={image},format=raw')
    cmd = [qemu, '-M', mach, '-m', ram,
           '-drive', f'{disk},if=sd,index=0,id=emmc,{SPARSE}']
    if sdcard:
        cmd += ['-drive', f'file={sdcard},if=sd,index=1,format=raw']
    if not audio:
        cmd += ['-audiodev', 'none,id=mute']
    cmd += ['-name', 'Galaxy Tab 3 Lite (SM-T110)',
            '-d', 'guest_errors', '-D', qemu_log_path(image)]
    if quick and mode == 'normal' and quick_has_snapshot(image):
        cmd += ['-loadvm', QUICK_TAG]
    if qmp_port:
        cmd += ['-qmp', f'tcp:127.0.0.1:{qmp_port},server=on,wait=off']
    cmd += extra or []
    return cmd


class QMP:
    """Tiny QMP client, used for the hardware buttons."""

    def __init__(self, port):
        self.port = port
        self.s = None

    def _connect(self):
        s = socket.create_connection(('127.0.0.1', self.port), timeout=3)
        f = s.makefile('rw')
        f.readline()
        f.write(json.dumps({'execute': 'qmp_capabilities'}) + '\n')
        f.flush()
        f.readline()
        self.s, self.f = s, f

    def cmd(self, name, **args):
        if not self.s:
            self._connect()
        self.f.write(json.dumps({'execute': name, 'arguments': args}) + '\n')
        self.f.flush()
        while True:
            r = json.loads(self.f.readline())
            if 'event' not in r:
                return r

    def key(self, qcode, hold_ms=150):
        return self.cmd('send-key', keys=[{'type': 'qcode', 'data': qcode}],
                        **{'hold-time': hold_ms})


# keyboard shortcuts the goyawifi machine understands (also usable in the
# QEMU window itself)
KEYS = {'Power': 'end', 'Home': 'home', 'Volume +': 'pgup', 'Volume -': 'pgdn'}


# ------------------------------------------------------------ the window

def gui():
    import tkinter as tk
    from tkinter import ttk, filedialog, messagebox

    root = tk.Tk()
    root.title('Galaxy Tab 3 Lite emulator')
    root.minsize(720, 560)
    try:
        ttk.Style().theme_use('vista' if WIN else 'clam')
    except tk.TclError:
        pass

    v = {k: tk.StringVar() for k in ('image', 'dumps', 'boot', 'recovery', 'zip',
                                      'odin', 'qemu', 'mode', 'chain', 'ram')}
    v['qemu'].set(find_qemu())
    v['mode'].set('normal')
    v['chain'].set('sboot')
    v['ram'].set('1G')
    v['image'].set(os.path.join(os.path.expanduser('~'), 'goyawifi-tablet.img'))
    portrait = tk.BooleanVar(value=True)
    quick = tk.BooleanVar(value=True)
    wipe = tk.BooleanVar(value=True)
    emufix = tk.BooleanVar(value=True)
    state = {'proc': None, 'qmp': None, 'busy': False}
    logq = queue.Queue()

    def log(msg):
        logq.put(msg)

    def pump():
        try:
            while True:
                m = logq.get_nowait()
                logbox.configure(state='normal')
                logbox.insert('end', m + '\n')
                logbox.see('end')
                logbox.configure(state='disabled')
        except queue.Empty:
            pass
        running = state['proc'] is not None and state['proc'].poll() is None
        status.set('tablet running' if running else
                   ('working ...' if state['busy'] else 'ready'))
        for b in hwbuttons:
            b.configure(state='normal' if running and state['qmp'] else 'disabled')
        root.after(150, pump)

    def work(fn, *args, **kw):
        if state['busy']:
            messagebox.showinfo('Busy', 'Wait for the current step to finish.')
            return

        def run():
            state['busy'] = True
            try:
                fn(*args, log=log, **kw)
            except Exception as e:          # show every failure in the log
                log(f"ERROR: {e}")
            finally:
                state['busy'] = False
        threading.Thread(target=run, daemon=True).start()

    def browse(var, kind, title, types=None, save=False):
        if kind == 'dir':
            p = filedialog.askdirectory(title=title)
        elif save:
            p = filedialog.asksaveasfilename(title=title, defaultextension='.img',
                                             filetypes=types or [('All', '*')])
        else:
            p = filedialog.askopenfilename(title=title, filetypes=types or [('All', '*')])
        if p:
            var.set(p)

    def row(parent, r, label, var, kind='file', types=None, save=False):
        ttk.Label(parent, text=label).grid(row=r, column=0, sticky='w', padx=6, pady=3)
        ttk.Entry(parent, textvariable=var).grid(row=r, column=1, sticky='ew', padx=6)
        ttk.Button(parent, text='Browse...',
                   command=lambda: browse(var, kind, label, types, save)).grid(row=r, column=2, padx=6)

    # tablet image (shared by every tab)
    top = ttk.Frame(root, padding=8)
    top.pack(fill='x')
    top.columnconfigure(1, weight=1)
    row(top, 0, 'Tablet image (eMMC)', v['image'], types=[('eMMC image', '*.img'), ('All', '*')], save=True)

    nb = ttk.Notebook(root)
    nb.pack(fill='both', expand=False, padx=8)

    # 1. new tablet
    t1 = ttk.Frame(nb, padding=8)
    t1.columnconfigure(1, weight=1)
    nb.add(t1, text='1. Make a tablet')
    ttk.Label(t1, wraplength=640, text=(
        'Creates a blank 8 GB tablet storage chip. Point "Bootloader dumps" at the folder '
        'with timh.bin, obm.bin, DTim.*, loke_*.bin and param.lfs to get the real Samsung '
        'boot logo and bootloader; leave it empty and the emulator boots Android directly.'
    )).grid(row=0, column=0, columnspan=3, sticky='w', pady=(0, 6))
    row(t1, 1, 'Bootloader dumps (folder)', v['dumps'], kind='dir')
    row(t1, 2, 'boot.img (optional)', v['boot'], types=[('Android boot image', '*.img'), ('All', '*')])
    row(t1, 3, 'recovery.img (optional)', v['recovery'], types=[('Android boot image', '*.img'), ('All', '*')])

    def do_new():
        img = v['image'].get()
        if os.path.exists(img) and not messagebox.askyesno(
                'Overwrite?', f'{img} exists. Replace it with a blank tablet?'):
            return
        work(step_new, img, v['dumps'].get() or None, v['boot'].get() or None,
             v['recovery'].get() or None)
    ttk.Button(t1, text='Create tablet image', command=do_new).grid(row=4, column=1, sticky='w', pady=6)

    # 2. install a ROM
    t2 = ttk.Frame(nb, padding=8)
    t2.columnconfigure(1, weight=1)
    nb.add(t2, text='2. Install Android')
    ttk.Label(t2, wraplength=640, text=(
        'Installs a ROM zip (for example cm-11-...-goyawifi.zip) the same way TWRP does on '
        'the real tablet. "Emulator fixes" switches Android to software graphics, because '
        'the emulator has no GPU. Odin packages (.tar / .tar.md5) are written directly.'
    )).grid(row=0, column=0, columnspan=3, sticky='w', pady=(0, 6))
    row(t2, 1, 'ROM .zip', v['zip'], types=[('Flashable zip', '*.zip'), ('All', '*')])
    ttk.Checkbutton(t2, text='Wipe data and cache first', variable=wipe).grid(row=2, column=1, sticky='w')
    cf = ttk.Frame(t2)
    cf.grid(row=3, column=1, sticky='w')
    ttk.Checkbutton(cf, text='Emulator fixes (software graphics, no GPU driver)',
                    variable=emufix).pack(side='left')
    bootanim = tk.BooleanVar(value=True)
    ttk.Checkbutton(cf, text='Boot animation (untick for the fastest boot, ~10 s less)',
                    variable=bootanim).pack(side='left', padx=12)

    def do_install():
        if not os.path.isfile(v['image'].get()):
            messagebox.showerror('No tablet', 'Make a tablet image first (tab 1).')
            return
        work(step_install, v['image'].get(), v['zip'].get(), wipe.get(), emufix.get(),
             v['qemu'].get(), proc_cb=lambda p: state.update(proc=p),
             bootanim=bootanim.get())
    ib = ttk.Frame(t2)
    ib.grid(row=4, column=1, sticky='w', pady=6)
    ttk.Button(ib, text='Install zip', command=do_install).pack(side='left')

    def do_fix():
        if not os.path.isfile(v['image'].get()):
            messagebox.showerror('No tablet', 'Make a tablet image first (tab 1).')
            return
        work(step_fix, v['image'].get(), v['qemu'].get(),
             proc_cb=lambda p: state.update(proc=p), bootanim=bootanim.get())
    ttk.Button(ib, text='Apply emulator fixes only', command=do_fix).pack(side='left', padx=8)
    ttk.Label(ib, text='(updates an installed ROM and TWRP: colours, keyboard, '
              'sensors, empty partitions)').pack(side='left')
    row(t2, 5, 'Odin package', v['odin'], types=[('Odin package', '*.tar *.md5'), ('All', '*')])
    ttk.Button(t2, text='Flash with "Odin"',
               command=lambda: work(step_odin, v['image'].get(), [v['odin'].get()])
               ).grid(row=6, column=1, sticky='w', pady=6)

    # 3. run
    t3 = ttk.Frame(nb, padding=8)
    t3.columnconfigure(1, weight=1)
    nb.add(t3, text='3. Power on')
    ttk.Label(t3, text='Start in').grid(row=0, column=0, sticky='w', padx=6)
    modes = ttk.Frame(t3)
    modes.grid(row=0, column=1, sticky='w')
    for txt, val in (('Android', 'normal'), ('Recovery (TWRP)', 'recovery')):
        ttk.Radiobutton(modes, text=txt, value=val, variable=v['mode']).pack(side='left', padx=4)
    ttk.Label(t3, text='Bootloader').grid(row=1, column=0, sticky='w', padx=6)
    ch = ttk.Frame(t3)
    ch.grid(row=1, column=1, sticky='w')
    ttk.Radiobutton(ch, text='Samsung S-Boot from the dumps', value='sboot',
                    variable=v['chain']).pack(side='left', padx=4)
    ttk.Radiobutton(ch, text='Skip it (faster)', value='fake',
                    variable=v['chain']).pack(side='left', padx=4)
    ttk.Checkbutton(t3, text='Portrait (hold the tablet upright)',
                    variable=portrait).grid(row=2, column=1, sticky='w')
    qf = ttk.Frame(t3)
    qf.grid(row=3, column=1, sticky='w')
    ttk.Checkbutton(qf, text='Quick boot: resume from the saved state (if there is one)',
                    variable=quick).pack(side='left')

    def do_forget():
        if state['proc'] and state['proc'].poll() is None:
            messagebox.showinfo('Running', 'Switch the tablet off first.')
            return
        if not os.path.exists(quick_path(v['image'].get())):
            log('there is no quick-boot state to forget')
            return
        work(quick_discard, v['image'].get(), qemu=v['qemu'].get())
    ttk.Button(qf, text='Forget saved state', command=do_forget).pack(side='left', padx=8)
    row(t3, 5, 'QEMU program', v['qemu'], types=[('qemu-system-arm', 'qemu-system-arm*'), ('All', '*')])

    def do_run():
        img = v['image'].get()
        if not os.path.isfile(img):
            messagebox.showerror('No tablet', 'Make a tablet image first (tab 1).')
            return
        if state['proc'] and state['proc'].poll() is None:
            messagebox.showinfo('Running', 'The tablet is already on.')
            return
        port = free_port()
        cmd = qemu_command(img, v['mode'].get(), v['chain'].get(), v['qemu'].get(),
                           v['ram'].get(), portrait.get(), port, quick=quick.get())
        if '-loadvm' in cmd:
            log('resuming the saved quick-boot state ...')
        log('$ ' + ' '.join(cmd))
        try:
            p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 stdin=subprocess.DEVNULL, text=True, errors='replace')
        except OSError as e:
            log(f"ERROR: cannot start QEMU: {e}")
            return
        state['proc'] = p
        state['qmp'] = QMP(port)

        def reader():
            for line in p.stdout:
                log(line.rstrip())
            log(f"tablet switched off (exit code {p.wait()})")
            state['qmp'] = None
        threading.Thread(target=reader, daemon=True).start()
        log('Keys in the tablet window: End = Power, Home = Home, PgUp/PgDn = Volume. '
            'Click/drag with the mouse to touch the screen. When Android is up, '
            'click "Save quick boot" to start in seconds next time.')
        log(f'QEMU log: {qemu_log_path(img)}')
    ttk.Button(t3, text='Power on', command=do_run).grid(row=4, column=1, sticky='w', pady=6)

    # hardware buttons + log
    hw = ttk.LabelFrame(root, text='Tablet buttons', padding=6)
    hw.pack(fill='x', padx=8, pady=6)
    hwbuttons = []

    def press(qcode, hold):
        try:
            state['qmp'].key(qcode, hold)
        except Exception as e:
            log(f"button: {e}")
    for name, qc in KEYS.items():
        b = ttk.Button(hw, text=name, command=lambda q=qc: press(q, 150))
        b.pack(side='left', padx=4)
        hwbuttons.append(b)
    b = ttk.Button(hw, text='Hold Power (menu)', command=lambda: press('end', 2000))
    b.pack(side='left', padx=4)
    hwbuttons.append(b)

    def do_save():
        img = v['image'].get()

        def run(log):
            quick_save(state['qmp'], img, log)
        work(run)
    b = ttk.Button(hw, text='Save quick boot', command=do_save)
    b.pack(side='left', padx=4)
    hwbuttons.append(b)

    # emulated accelerometer (Android axes, m/s^2)
    sf = ttk.LabelFrame(root, text='Sensors (accelerometer)', padding=6)
    sf.pack(fill='x', padx=8, pady=(0, 6))
    acc = [tk.DoubleVar(value=x) for x in (0.0, 9.81, 0.0)]

    def send_accel(*_):
        if not state['qmp']:
            return
        val = ','.join(f'{a.get():.2f}' for a in acc)
        try:
            r = state['qmp'].cmd('qom-set', path='/machine', property='accel', value=val)
            if 'error' in r:
                log(f"sensors: {r['error'].get('desc')}")
        except Exception as e:
            log(f"sensors: {e}")

    def preset(x, y, z):
        for a, val in zip(acc, (x, y, z)):
            a.set(val)
        send_accel()
    pf = ttk.Frame(sf)
    pf.pack(fill='x')
    for name, xyz in (('Upright', (0, 9.81, 0)), ('Turned left', (9.81, 0, 0)),
                      ('Turned right', (-9.81, 0, 0)), ('Upside down', (0, -9.81, 0)),
                      ('Flat on a table', (0, 0, 9.81)), ('Face down', (0, 0, -9.81))):
        b = ttk.Button(pf, text=name, command=lambda t=xyz: preset(*t))
        b.pack(side='left', padx=3)
        hwbuttons.append(b)
    lf = ttk.Frame(sf)
    lf.pack(fill='x', pady=(4, 0))
    for i, axis in enumerate('XYZ'):
        ttk.Label(lf, text=f'{axis}').pack(side='left', padx=(8 if i else 0, 2))
        sc = ttk.Scale(lf, from_=-19.6, to=19.6, variable=acc[i], length=150)
        sc.pack(side='left')
        sc.bind('<ButtonRelease-1>', send_accel)
        txt = tk.StringVar(value=f'{acc[i].get():5.2f}')
        acc[i].trace_add('write', lambda *_, a=acc[i], t=txt: t.set(f'{a.get():5.2f}'))
        ttk.Label(lf, textvariable=txt, width=6).pack(side='left')
    ttk.Label(lf, text='m/s²   (9.81 = 1 g)').pack(side='left', padx=8)

    # emulated GPS position (degrees, metres)
    gf = ttk.LabelFrame(root, text='GPS position', padding=6)
    gf.pack(fill='x', padx=8, pady=(0, 6))
    gps = {k: tk.StringVar(value=d) for k, d in
           (('lat', '51.47781'), ('lon', '-0.00150'), ('alt', '45'),
            ('speed', '0'), ('bearing', '0'))}

    def send_gps(*_):
        if not state['qmp']:
            return
        try:
            val = ','.join(str(float(gps[k].get())) for k in
                           ('lat', 'lon', 'alt', 'speed', 'bearing'))
        except ValueError:
            log('gps: numbers only (latitude, longitude in degrees)')
            return
        try:
            r = state['qmp'].cmd('qom-set', path='/machine', property='gps', value=val)
            if 'error' in r:
                log(f"gps: {r['error'].get('desc')}")
        except Exception as e:
            log(f"gps: {e}")

    def gps_preset(lat, lon, alt):
        gps['lat'].set(str(lat)); gps['lon'].set(str(lon)); gps['alt'].set(str(alt))
        send_gps()
    for key, label, w in (('lat', 'Latitude', 11), ('lon', 'Longitude', 11),
                          ('alt', 'Altitude m', 6), ('speed', 'Speed m/s', 5),
                          ('bearing', 'Bearing °', 5)):
        ttk.Label(gf, text=label).pack(side='left', padx=(6, 2))
        e = ttk.Entry(gf, textvariable=gps[key], width=w)
        e.pack(side='left')
        e.bind('<Return>', send_gps)
    b = ttk.Button(gf, text='Set', command=send_gps)
    b.pack(side='left', padx=6)
    hwbuttons.append(b)
    pm = tk.Menubutton(gf, text='Places', relief='raised')
    menu = tk.Menu(pm, tearoff=0)
    for name, pos in (('Greenwich', (51.47781, -0.0015, 45)),
                      ('Seoul (Samsung)', (37.2575, 127.0533, 40)),
                      ('New York', (40.7580, -73.9855, 10)),
                      ('Budapest', (47.4979, 19.0402, 105)),
                      ('Tokyo', (35.6586, 139.7454, 40))):
        menu.add_command(label=name, command=lambda p=pos: gps_preset(*p))
    pm['menu'] = menu
    pm.pack(side='left', padx=4)

    # fake GSM network (CyanogenMod 11 only: it is a phone ROM port)
    cf = ttk.LabelFrame(root, text='Phone network (CyanogenMod 11)', padding=6)
    cf.pack(fill='x', padx=8, pady=(0, 6))
    cnum = tk.StringVar(value='+15551234567')
    ctext = tk.StringVar(value='Hello from the host!')

    def modem(cmd):
        if not state['qmp']:
            return
        try:
            r = state['qmp'].cmd('qom-set', path='/machine', property='modem', value=cmd)
            if 'error' in r:
                log(f"phone: {r['error'].get('desc')}")
        except Exception as e:
            log(f"phone: {e}")
    ttk.Label(cf, text='Number').pack(side='left', padx=(0, 2))
    ttk.Entry(cf, textvariable=cnum, width=15).pack(side='left')
    for label, fn in (('Call the tablet', lambda: modem('call ' + cnum.get().strip())),
                      ('Hang up', lambda: modem('hangup'))):
        b = ttk.Button(cf, text=label, command=fn)
        b.pack(side='left', padx=3)
        hwbuttons.append(b)
    ttk.Entry(cf, textvariable=ctext, width=24).pack(side='left', padx=(8, 0))
    b = ttk.Button(cf, text='Send text', command=lambda: modem(
        'sms ' + cnum.get().strip() + ' ' + ctext.get()))
    b.pack(side='left', padx=3)
    hwbuttons.append(b)
    sig = tk.IntVar(value=24)
    ttk.Label(cf, text='Signal').pack(side='left', padx=(8, 2))
    sc = ttk.Scale(cf, from_=0, to=31, variable=sig, length=80)
    sc.pack(side='left')
    sc.bind('<ButtonRelease-1>', lambda *_: modem(f'signal {int(sig.get())}'))

    def force_off():
        if state['proc'] and state['proc'].poll() is None:
            state['proc'].terminate()
    b = ttk.Button(hw, text='Pull the battery', command=force_off)
    b.pack(side='right', padx=4)

    logbox = tk.Text(root, height=14, state='disabled', wrap='word',
                     font=('Consolas' if WIN else 'monospace', 9))
    logbox.pack(fill='both', expand=True, padx=8)
    status = tk.StringVar(value='ready')
    ttk.Label(root, textvariable=status, anchor='w').pack(fill='x', padx=8, pady=(2, 6))
    if not os.path.isfile(v['qemu'].get()):
        log(f"QEMU not found at {v['qemu'].get()} - set it on the 'Power on' tab.")
    root.after(150, pump)
    root.mainloop()


# ------------------------------------------------------------ command line

def main():
    if len(sys.argv) == 1:
        return gui()
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    n = sub.add_parser('new', help='make a new tablet image')
    n.add_argument('image')
    n.add_argument('--dumps', help='folder with the bootloader dump files')
    n.add_argument('--boot')
    n.add_argument('--recovery')
    n.add_argument('--pit')
    o = sub.add_parser('odin', help='flash Odin packages')
    o.add_argument('image')
    o.add_argument('packages', nargs='+')
    i = sub.add_parser('install', help='install a recovery-flashable ROM zip')
    i.add_argument('image')
    i.add_argument('zip')
    i.add_argument('--no-wipe', action='store_true')
    i.add_argument('--no-emufix', action='store_true')
    i.add_argument('--no-bootanim', action='store_true',
                   help='switch the boot animation off (fastest boot)')
    i.add_argument('--qemu')
    r = sub.add_parser('run', help='power the tablet on')
    r.add_argument('image')
    r.add_argument('--mode', default='normal', choices=['normal', 'recovery'])
    r.add_argument('--chain', default='sboot', choices=['sboot', 'fake'])
    r.add_argument('--qemu')
    r.add_argument('--landscape', action='store_true')
    r.add_argument('--cold', action='store_true', help='ignore the saved quick-boot state')
    r.add_argument('--no-audio', action='store_true',
                   help='no sound (default: the host\'s default audio output)')
    r.add_argument('--gps', metavar='LAT,LON[,ALT[,SPEED[,BEARING]]]',
                   help='emulated GPS position (degrees, metres, m/s, degrees); '
                        'default Greenwich')
    fx = sub.add_parser('fix', help='format empty partitions and re-apply the '
                        'emulator fixes (colours, keyboard) to an installed ROM')
    fx.add_argument('image')
    fx.add_argument('--no-bootanim', action='store_true',
                    help='switch the boot animation off (fastest boot)')
    fx.add_argument('--qemu')
    fq = sub.add_parser('forget-quickboot', help='merge and delete the quick-boot state')
    fq.add_argument('image')
    r.add_argument('extra', nargs=argparse.REMAINDER, help='more QEMU options after --')
    a = ap.parse_args()
    if a.cmd == 'new':
        step_new(a.image, a.dumps, a.boot, a.recovery, a.pit)
    elif a.cmd == 'odin':
        step_odin(a.image, a.packages)
    elif a.cmd == 'install':
        step_install(a.image, a.zip, not a.no_wipe, not a.no_emufix, a.qemu,
                     bootanim=not a.no_bootanim)
    elif a.cmd == 'fix':
        step_fix(a.image, a.qemu, bootanim=not a.no_bootanim)
    elif a.cmd == 'forget-quickboot':
        quick_discard(a.image)
    elif a.cmd == 'run':
        extra = [x for x in a.extra if x != '--']
        cmd = qemu_command(a.image, a.mode, a.chain, a.qemu, portrait=not a.landscape,
                           extra=extra, quick=not a.cold, audio=not a.no_audio,
                           gps=a.gps)
        print('$ ' + ' '.join(cmd))
        sys.exit(subprocess.call(cmd))


if __name__ == '__main__':
    main()
