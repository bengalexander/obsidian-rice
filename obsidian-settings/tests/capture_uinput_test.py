#!/usr/bin/env python3
"""Optional physical-input test (KEY-04/06/AT-24) using a temporary uinput keyboard.
Requires passwordless sudo for /dev/uinput (or run with access). Uses isolated memory GSettings."""
import os, sys, time, subprocess, tempfile, shutil, traceback
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN=sys.argv[1] if len(sys.argv)>1 else os.path.join(ROOT,'build','obsidian-settings')
HELPER=sys.argv[2] if len(sys.argv)>2 else '/tmp/opencode/uinput_send'
d=tempfile.mkdtemp(prefix='obs-capture-'); os.makedirs(d+'/gnome-shell')
ext=os.path.expanduser('~/.local/share/gnome-shell/extensions')
if os.path.isdir(ext): os.symlink(ext, d+'/gnome-shell/extensions')
env=dict(os.environ); env.update({'XDG_DATA_HOME':d,'GSETTINGS_BACKEND':'memory','GTK_A11Y':'atspi','AT_SPI_BUS_ADDRESS':os.environ.get('AT_SPI_BUS_ADDRESS','unix:path=/run/user/%d/at-spi/bus'%os.getuid())})
import gi; gi.require_version('Atspi','2.0'); from gi.repository import Atspi
fails=0
def check(c,m):
    global fails
    print(('ok: ' if c else 'FAIL: ')+m, flush=True)
    if not c: fails+=1
def walk(node,depth=0,out=None):
    if out is None: out=[]
    if depth>50 or node is None: return out
    try: role=node.get_role_name(); name=node.get_name(); n=node.get_child_count()
    except Exception: return out
    out.append((depth,role,name,node))
    for j in range(min(n,600)):
        ch=node.get_child_at_index(j)
        if ch: walk(ch,depth+1,out)
    return out
def send(keys):
    r=subprocess.run(['sudo','-n',HELPER]+keys,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    if r.returncode!=0:
        print('uinput helper failed:', r.stderr.decode()[:200])
    return r.returncode==0
p=subprocess.Popen([BIN],env=env,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
try:
    app=None
    for _ in range(100):
        time.sleep(0.2); desk=Atspi.get_desktop(0)
        for i in range(desk.get_child_count()):
            a=desk.get_child_at_index(i)
            try:
                if a and 'obsidian' in a.get_name() and a.get_process_id()==p.pid: app=a
            except Exception: pass
        if app: break
    time.sleep(1.0)
    check(app is not None,'app appears on accessibility bus')
    def find(role,name,root=None,sub=False):
        for dd,rr,nn,node in walk(root or app):
            if rr==role and ((sub and name in nn) or (not sub and nn==name)): return node
        return None
    side=find('list','')
    side.select_child(6); time.sleep(1.0)
    edit=find('button','Edit shortcut: Launch GNOME Terminal (Super+Q baseline)')
    check(edit is not None,'edit shortcut button available')
    edit.do_action(0); time.sleep(0.9)
    frame=None
    for dd,rr,nn,node in walk(app):
        if rr=='frame' and nn=='Record shortcut': frame=node
    check(frame is not None,'capture dialog frame created')
    if frame:
        try: active = frame.get_state_set().contains(Atspi.StateType.ACTIVE)
        except Exception: active = True
        check(active,'capture dialog is active before physical input')
        if active:
            ok=send(['F9']); check(ok,'injected F9 key via temporary uinput keyboard')
            time.sleep(0.7)
            text=[nn for dd,rr,nn,node in walk(frame) if rr=='label']
            check(any('F9' in x for x in text),'capture displays F9 accelerator')
            asg=find('button','Assign',root=frame)
            check(asg is not None and asg.get_state_set().contains(Atspi.StateType.SENSITIVE),'Assign enabled after capture')
            ok=send(['ESC']); check(ok,'injected Escape key via temporary uinput keyboard')
            time.sleep(0.7)
            check(find('button','Assign',root=app) is None,'Escape cancels capture dialog')
            # Reopen, capture F9, Assign -> staged pending, then Discard
            edit.do_action(0); time.sleep(0.9)
            frame=None
            for dd,rr,nn,node in walk(app):
                if rr=='frame' and nn=='Record shortcut': frame=node
            if frame and frame.get_state_set().contains(Atspi.StateType.ACTIVE):
                send(['F9']); time.sleep(0.7)
                asg=find('button','Assign',root=frame)
                if asg: asg.do_action(0); time.sleep(0.9)
                labels=[nn for dd,rr,nn,node in walk(app) if rr=='label']
                check(any('1 pending change' in x for x in labels),'Assign stages one pending shortcut change')
                dis=find('button','Discard')
                if dis and dis.get_state_set().contains(Atspi.StateType.SENSITIVE):
                    dis.do_action(0); time.sleep(0.8)
                labels=[nn for dd,rr,nn,node in walk(app) if rr=='label']
                check(any('No pending changes' in x for x in labels),'Discard clears staged shortcut change')
finally:
    if p.poll() is None:
        p.terminate()
        try: p.wait(timeout=3)
        except: p.kill()
    err=p.stderr.read().decode()
    check('AddressSanitizer' not in err and err.strip()=='','stderr clean')
    shutil.rmtree(d,ignore_errors=True)
print('\nCAPTURE UINPUT', 'PASS' if fails==0 else 'FAIL (%d)'%fails)
sys.exit(0 if fails==0 else 1)
