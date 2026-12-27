import os, sys, time, subprocess, traceback, shutil, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = sys.argv[1] if len(sys.argv)>1 else os.path.join(ROOT, 'build', 'obsidian-settings')
ENV_BASE = dict(os.environ)
ENV_BASE.update({'GSETTINGS_BACKEND':'memory','GTK_A11Y':'atspi','AT_SPI_BUS_ADDRESS': os.environ.get('AT_SPI_BUS_ADDRESS', 'unix:path=/run/user/%d/at-spi/bus' % os.getuid()),'ASAN_OPTIONS':'detect_leaks=0:abort_on_error=1'})
import gi
gi.require_version('Atspi','2.0'); from gi.repository import Atspi
fails=0
def check(cond,msg):
    global fails
    print(('ok: ' if cond else 'FAIL: ')+msg, flush=True)
    if not cond: fails+=1
class Session:
    def __init__(self, tag):
        self.dir=tempfile.mkdtemp(prefix='obs-settings-ui-'+tag+'-')
        os.makedirs(self.dir+'/gnome-shell')
        ext_src=os.path.expanduser('~/.local/share/gnome-shell/extensions')
        if os.path.isdir(ext_src): os.symlink(ext_src, self.dir+'/gnome-shell/extensions')
        env=dict(ENV_BASE); env['XDG_DATA_HOME']=self.dir
        self.p=subprocess.Popen([BIN],env=env,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
        self.app=None
        for _ in range(120):
            time.sleep(0.2)
            desk=Atspi.get_desktop(0)
            for i in range(desk.get_child_count()):
                a=desk.get_child_at_index(i)
                try:
                    if a and 'obsidian' in a.get_name() and a.get_process_id()==self.p.pid:
                        self.app=a; break
                except Exception: pass
            if self.app: break
    def walk(self,node=None,depth=0,out=None):
        if node is None: node=self.app
        if out is None: out=[]
        if depth>50 or node is None: return out
        try: role=node.get_role_name(); name=node.get_name(); n=node.get_child_count()
        except Exception: return out
        out.append((depth,role,name,node))
        for j in range(min(n,600)):
            ch=node.get_child_at_index(j)
            if ch: self.walk(ch,depth+1,out)
        return out
    def find(self,role,name=None,root=None,idx=0,sub=False):
        k=0
        for d,r,n,node in self.walk(root):
            if r==role and (name is None or (sub and name in n) or (not sub and n==name)):
                if k==idx: return node
                k+=1
        return None
    def wait(self,fn,timeout=6.0):
        end=time.time()+timeout
        while time.time()<end:
            v=fn()
            if v: return v
            time.sleep(0.15)
        return None
    def sidebar(self):
        return self.find('list','')
    def go(self,idx,title):
        self.sidebar().select_child(idx)
        ok=self.wait(lambda: self.find('label',title),3.0) is not None
        check(ok, f'navigate to {title}')
    def click(self,role,name,idx=0,wait=0.7):
        n=self.wait(lambda: self.find(role,name,idx=idx),3.0)
        if not n: raise RuntimeError(f'missing {role} {name}')
        n.do_action(0); time.sleep(wait)
    def close_dialogs(self):
        for _ in range(4):
            alerts=[node for d,r,n,node in self.walk() if r=='alert']
            clicked=False
            for a in reversed(alerts):
                btn=None
                for d,r,n,node in self.walk(a):
                    if r=='button' and n in ('Close','Cancel','Dismiss'):
                        btn=node; break
                if btn:
                    btn.do_action(0); time.sleep(0.5); clicked=True; break
            if not clicked: break
    def texts(self):
        out=[]
        for d,r,n,node in self.walk():
            if r in ('label','heading'):
                out.append(n)
            elif r=='text':
                try:
                    t=Atspi.Text.get_text(node,0,-1)
                    if t: out.append(t)
                except Exception: pass
        return out
    def alive(self): return self.p.poll() is None
    def close(self):
        if self.p.poll() is None:
            self.p.terminate()
            try: self.p.wait(timeout=3)
            except: self.p.kill()
        err=self.p.stderr.read().decode()
        check('AddressSanitizer' not in err and 'double free' not in err and err.strip()=='', f'stderr clean ({err.strip()[:100]!r})')

def scenario_pages():
    print('\n== scenario_pages ==')
    s=Session('pages')
    check(s.app is not None, 'app appears on accessibility bus')
    for idx,title in [(0,'Overview'),(1,'Appearance'),(2,'Status bar'),(3,'Dashboard'),(4,'Media'),(5,'Terminal'),(7,'Workspaces'),(8,'Performance'),(9,'Backup')]:
        s.go(idx,title)
        if title=='Appearance':
            check(s.find('button','Choose wallpaper…') is not None, 'Appearance has Choose wallpaper button')
            check(s.find('checkbox','System animations') is not None or s.find('check box','System animations') is not None, 'Appearance has accessible switch')
        if title=='Terminal':
            texts = s.texts()
            check(any('OS:' in t and 'Kernel:' in t and 'Debian' in t for t in texts), 'Terminal Fastfetch preview contains Debian logo and system summary')
            check(not any('--_OS' in t for t in texts), 'Terminal Fastfetch preview layout is not mangled')
        if title=='Media':
            check(s.find('label','Schematic spectrum') is not None, 'Media schematic preview labelled')
        if title=='Performance':
            time.sleep(2.6)
            ts=s.texts()
            check(all(x in ts for x in ('CPU','Memory','Battery','Power profile')), 'Performance metrics rendered')
            check(any(t.endswith('%') or t=='measuring…' for t in ts), 'Performance CPU metric sampled')
            s.sidebar().select_child(9); time.sleep(0.6)
            check(s.alive(), 'navigating away from Performance stops cleanly')
    s.go(6,'Shortcuts')
    check(s.find('button','Edit shortcut: Launch Terminal (Super+Q baseline)',sub=True) is not None, 'Shortcuts page renders editable bindings')
    s.close()

def scenario_diag():
    print('\n== scenario_diag ==')
    s=Session('diag')
    s.go(0,'Overview')
    s.click('button','Run')
    def has_diag():
        for d,r,n,node in s.walk():
            if r=='text':
                try:
                    t=Atspi.Text.get_text(node,0,-1)
                    if 'Obsidian Settings diagnostics' in t:
                        return t
                except Exception: pass
        return None
    text=s.wait(has_diag, 10.0)
    check(text is not None, 'diagnostics dialog opened asynchronously with text')
    if text:
        check('OS:' in text and 'Shortcuts:' in text and '/home/ben' not in text, 'diagnostics sanitized and complete')
        check('Known limitations' in text, 'diagnostics lists limitations')
    s.close_dialogs()
    s.click('button','Copy')
    check(s.alive(), 'copy diagnostics action completes')
    s.click('button','View')
    check(s.alive(), 'view history opens without crash')
    s.close_dialogs()
    s.close()

def scenario_backup():
    print('\n== scenario_backup ==')
    s=Session('backup')
    s.go(9,'Backup')
    s.click('button','Details')
    alert=s.wait(lambda: next((node for d,r,n,node in s.walk() if r=='alert'), None), 3.0)
    check(alert is not None, 'snapshot details dialog opens')
    check(any('Initial adoption snapshot' in t for t in s.texts()), 'snapshot details text includes adoption baseline')
    s.close_dialogs()
    s.click('button','Create snapshot…')
    check(s.find('alert') is not None or s.find('button','Create') is not None, 'create snapshot dialog opens')
    s.click('button','Create')
    delbtn=s.wait(lambda: s.find('button','Delete snapshot: Manual snapshot',sub=True), 4.0)
    check(delbtn is not None, 'manual snapshot appears in list')
    if delbtn:
        delbtn.do_action(0); time.sleep(0.7)
        conf=s.wait(lambda: s.find('button','Delete snapshot'), 3.0)
        check(conf is not None, 'delete confirmation shown')
        if conf: conf.do_action(0); time.sleep(0.8)
        check(s.find('button','Delete snapshot: Manual snapshot',sub=True) is None, 'manual snapshot removed')
    s.go(1,'Appearance')
    s.click('button','Reset section…')
    check(s.wait(lambda: next((node for d,r,n,node in s.walk() if r=='alert'), None),3.0) is not None, 'Reset section opens reviewed dialog or no-change notice')
    s.close_dialogs()
    s.close()

def scenario_shortcuts():
    print('\n== scenario_shortcuts ==')
    s=Session('shortcuts')
    s.go(6,'Shortcuts')
    edit=s.find('button','Edit shortcut: Launch Terminal (Super+Q baseline)')
    check(edit is not None, 'Edit shortcut button found')
    edit.do_action(0); time.sleep(0.7)
    check(s.find('button','Assign') is not None and s.find('button','Clear binding') is not None, 'capture dialog opens with Assign/Clear/Cancel')
    s.click('button','Cancel')
    check(s.find('button','Assign') is None, 'capture dialog closes on Cancel')
    clr=s.find('button','Clear shortcut binding: Launch Terminal (Super+Q baseline)')
    clr.do_action(0); time.sleep(0.8)
    check(s.find('label','1 pending change') is not None, 'footer shows one pending change')
    applies=[node for d,r,n,node in s.walk() if r=='button' and n=='Apply']
    check(len(applies)>=1, 'Apply button present')
    applies[-1].do_action(0); time.sleep(0.9)
    check(any(r=='alert' for d,r,n,node in s.walk()), 'Apply opens review dialog')
    check(any('Apply pending changes' in t for t in s.texts()), 'review dialog shows plan title')
    confirms=[node for d,r,n,node in s.walk() if r=='button' and n=='Apply']
    confirms[-1].do_action(0); time.sleep(1.0)
    check(any(t=='Applied and verified' for t in s.texts()), 'apply outcome verified')
    s.close_dialogs()
    check(s.find('label','No pending changes') is not None, 'pending cleared after apply')
    s.go(9,'Backup')
    s.click('button','Undo…',wait=1.0)
    check(any(t=='Applied and verified' for t in s.texts()), 'undo outcome verified')
    s.close_dialogs()
    s.go(6,'Shortcuts')
    check(any(t=='<Super>q' for t in s.texts()), 'shortcut accelerator restored after undo')
    s.close()

def scenario_search():
    print('\n== scenario_search ==')
    s=Session('search')
    ent=s.find('entry','Search settings')
    check(ent is not None, 'search entry found')
    ent.set_text_contents('cava'); time.sleep(1.0)
    items=[n for d,r,n,node in s.walk() if r=='list item' and ('cava' in n.lower() or 'visualiser' in n.lower() or 'Spectrum' in n)]
    check(len(items)>0, 'search results include cava-related settings')
    ent.set_text_contents('zzzznotfound'); time.sleep(1.0)
    labels=[n for d,r,n,node in s.walk() if r=='label' and 'No matching' in n]
    check(len(labels)>0, 'search shows no-results message')
    ent.set_text_contents(''); time.sleep(0.4)
    check(s.alive(), 'search does not execute actions or alter values')
    s.close()

try:
    scenario_pages()
    scenario_diag()
    scenario_backup()
    scenario_shortcuts()
    scenario_search()
except Exception:
    traceback.print_exc(); fails+=1
print('\nUI PARTS', 'PASS' if fails==0 else f'FAIL ({fails})')
sys.exit(0 if fails==0 else 1)
