#!/usr/bin/env python3
"""B-05/B-07 lifecycle and close-behaviour checks for the native GTK host.
Uses temporary XDG_DATA_HOME and GSETTINGS_BACKEND=memory; never touches live settings."""
import os, sys, time, subprocess, tempfile, shutil, traceback
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN=sys.argv[1] if len(sys.argv)>1 else os.path.join(ROOT,'build','obsidian-settings')
fails=0
def check(cond,msg):
    global fails
    print(('ok: ' if cond else 'FAIL: ')+msg, flush=True)
    if not cond: fails+=1
def make_env(tag):
    d=tempfile.mkdtemp(prefix='obs-life-'+tag+'-')
    os.makedirs(d+'/gnome-shell',exist_ok=True)
    ext=os.path.expanduser('~/.local/share/gnome-shell/extensions')
    if os.path.isdir(ext): os.symlink(ext, d+'/gnome-shell/extensions')
    env=dict(os.environ)
    env.update({'XDG_DATA_HOME':d,'GSETTINGS_BACKEND':'memory','GTK_A11Y':'atspi',
                'AT_SPI_BUS_ADDRESS':os.environ.get('AT_SPI_BUS_ADDRESS','unix:path=/run/user/%d/at-spi/bus'%os.getuid()),
                'ASAN_OPTIONS':'detect_leaks=0:abort_on_error=1'})
    return env,d
import gi
gi.require_version('Atspi','2.0'); from gi.repository import Atspi
def wait_app(pid, timeout=8.0):
    end=time.time()+timeout
    while time.time()<end:
        desk=Atspi.get_desktop(0)
        for i in range(desk.get_child_count()):
            a=desk.get_child_at_index(i)
            try:
                if a and 'obsidian' in a.get_name() and a.get_process_id()==pid: return a
            except Exception: pass
        time.sleep(0.2)
    return None
def walk(node, depth=0, out=None):
    if out is None: out=[]
    if depth>40 or node is None: return out
    try: role=node.get_role_name(); name=node.get_name(); n=node.get_child_count()
    except Exception: return out
    out.append((depth,role,name,node))
    for j in range(min(n,400)):
        ch=node.get_child_at_index(j)
        if ch: walk(ch,depth+1,out)
    return out
def find(app,role,name,sub=False,alert_only=False):
    for d,r,n,node in walk(app):
        if r==role and ((sub and name in n) or (not sub and n==name)):
            if not alert_only: return node
            # check ancestor chain? simple caller handles alerts
    return None
def find_in(node,role,name):
    for d,r,n,nd in walk(node):
        if r==role and ((callable(name) and name(n)) or n==name): return nd
    return None
def start(env):
    p=subprocess.Popen([BIN],env=env,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
    app=wait_app(p.pid)
    if app: time.sleep(0.8)
    return p,app
def close_window_button(app):
    # Header bar window-close accessible button is the Close button outside alert dialogs.
    alerts=[node for d,r,n,node in walk(app) if r=='alert']
    for d,r,n,node in walk(app):
        if r=='button' and n=='Close':
            # exclude close buttons inside any alert subtree: check not descendant by walking alerts
            inside=False
            for a in alerts:
                if find_in(a,'button','Close') is node: inside=True
            if not inside: return node
    return None
def scenario_repeat(tag):
    print('\n== lifecycle repeat/close (%s) =='%tag, flush=True)
    for i in range(4):
        env,d=make_env(tag)
        p,app=start(env)
        check(app is not None, 'launch %d shows accessibility window'%i)
        if app is None:
            p.kill(); shutil.rmtree(d,ignore_errors=True); continue
        btn=close_window_button(app)
        check(btn is not None, 'window close control present')
        if btn: btn.do_action(0)
        try: rc=p.wait(timeout=4)
        except subprocess.TimeoutExpired:
            p.kill(); rc=-9
        err=p.stderr.read().decode()
        check(rc==0, 'clean exit %d after window close (rc=%s)'%(i,rc))
        if err.strip(): print('STDERR:', repr(err[:800]))
        check('AddressSanitizer' not in err and 'double free' not in err and err.strip()=='', 'no stderr on close %d'%i)
        shutil.rmtree(d,ignore_errors=True)
def scenario_second_instance():
    print('\n== second instance activation ==', flush=True)
    env,d=make_env('second')
    p,app=start(env)
    check(app is not None,'primary instance launched')
    p2=subprocess.Popen([BIN],env=env,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
    try:
        rc2=p2.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p2.kill(); rc2=-9
    check(rc2==0,'second instance exits cleanly (rc=%s)'%rc2)
    check(p.poll() is None,'primary instance remains alive')
    # count windows titled Obsidian Settings for our pid
    frames=[n for d,r,n,node in walk(app) if r=='frame' and n=='Obsidian Settings']
    check(len(frames)==1,'exactly one primary settings window after second activation')
    btn=close_window_button(app)
    if btn: btn.do_action(0)
    try: p.wait(timeout=4)
    except subprocess.TimeoutExpired: p.kill()
    err=p.stderr.read().decode()
    if err.strip(): print('STDERR:', repr(err[:800]))
    check(err.strip()=='','no stderr during second-instance activation')
    shutil.rmtree(d,ignore_errors=True)
def scenario_close_pending():
    print('\n== close with pending changes: cancel / discard / apply ==', flush=True)
    for action,expect_exit in (('Cancel',False),('Discard & close',True),('Apply…',True)):
        env,d=make_env('pending')
        p,app=start(env)
        if app is None: check(False,'launch for close-pending'); continue
        # navigate Shortcuts
        side=find(app,'list','')
        side.select_child(6); time.sleep(1.0)
        clr=find(app,'button','Clear shortcut binding: Launch GNOME Terminal (Super+Q baseline)')
        if not clr: check(False,'clear shortcut button found'); p.kill(); continue
        clr.do_action(0); time.sleep(0.8)
        btn=close_window_button(app)
        btn.do_action(0); time.sleep(0.8)
        alerts=[node for d,r,n,node in walk(app) if r=='alert']
        check(any(find_in(a,'label','Unapplied changes') for a in alerts), 'Unapplied changes dialog shown on close (%s)'%action)
        target=None
        for a in alerts:
            target=find_in(a,'button',action)
            if target: break
        check(target is not None,'response button %s present'%action)
        if target: target.do_action(0); time.sleep(0.9)
        if action=='Cancel':
            check(p.poll() is None,' Cancel keeps application open')
            check(find(app,'label','1 pending change') is not None,'pending draft preserved after Cancel')
            close_window_button(app).do_action(0); time.sleep(0.8)
            alerts=[node for d,r,n,node in walk(app) if r=='alert']
            dis=None
            for a in alerts:
                dis=find_in(a,'button','Discard & close')
                if dis: break
            if dis: dis.do_action(0); time.sleep(0.8)
        if action=='Apply…':
            # review dialog should appear with Apply confirm
            time.sleep(0.5)
            alerts=[node for d,r,n,node in walk(app) if r=='alert']
            conf=None
            for a in alerts:
                conf=find_in(a,'button','Apply')
                if conf: break
            check(conf is not None,' closing Apply opens confirmation review')
            if conf: conf.do_action(0); time.sleep(1.0)
        try: rc=p.wait(timeout=4)
        except subprocess.TimeoutExpired:
            p.kill(); rc=-9
        if expect_exit: check(rc==0,'%s closes cleanly (rc=%s)'%(action,rc))
        err=p.stderr.read().decode()
        if err.strip(): print('STDERR:', repr(err[:800]))
        check('AddressSanitizer' not in err and 'double free' not in err and err.strip()=='','no stderr during close-pending %s'%action)
        shutil.rmtree(d,ignore_errors=True)
try:
    scenario_repeat('repeat')
    scenario_second_instance()
    scenario_close_pending()
except Exception:
    traceback.print_exc(); fails+=1
print('\nLIFECYCLE', 'PASS' if fails==0 else 'FAIL (%d)'%fails)
sys.exit(0 if fails==0 else 1)
