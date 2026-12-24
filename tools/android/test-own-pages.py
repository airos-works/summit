#!/usr/bin/env python3
"""Press every button and link on Summit's own pages on an Android emulator.

    ANDROID_SERIAL=emulator-5554 tools/android/test-own-pages.py APK [CASE...]

Pages: the off-the-record question, error pages, HTTPS-Only, a blocked page's
warning, Reader view, the extension stores' offer, onion and Tor pages, and the
start page. It works with release packages, which no script can ask: buttons are
found by their colour in a picture or by their name on the screen. A press
counts only if something behind the button happened: a request at this script's
servers, or the screen it should open.

APK is uninstalled first and installed anew, so all of the app's data goes:
only emulators are accepted, with root (an image without the Play Store). It
needs adb, openssl and Pillow, and the emulator needs the internet: for the
stores, for Tor and for nip.io's names, which lead back to the emulator.
Pictures of each step go to $SUMMIT_TEST_OUTPUT, or to a new temporary folder.
"????" means that the page did not come, so its button was not tried.
"""
import http.server, json, os, re, socket, ssl, subprocess, sys, tempfile, threading, time
from PIL import Image, ImageChops

if len(sys.argv)<2 or not os.path.isfile(sys.argv[1]): sys.exit(__doc__)
APK,want=sys.argv[1],sys.argv[2:]
SER=os.environ.get('ANDROID_SERIAL','')
if not SER.startswith('emulator-'): sys.exit('ANDROID_SERIAL must name an emulator: the test uninstalls Summit with all its data')
PKG='works.airos.summit'; ACT=PKG+'/works.airos.summit.ui.MainActivity'; L='own'
R=os.environ.get('SUMMIT_TEST_OUTPUT') or tempfile.mkdtemp(prefix='summit-own-pages-'); os.makedirs(R,exist_ok=True)
D=f'/data/data/{PKG}/files/profile'; RES=[]; REQUESTS=[]; again=threading.Event()

def adb(*a,t=60,b=False):
    r=subprocess.run(['adb','-s',SER,*a],capture_output=True,timeout=t); return r.stdout if b else r.stdout.decode(errors='replace')
def sh(c,t=60): return adb('shell',c,t=t)
def shot(n):
    p=f'{R}/{n}.png'; open(p,'wb').write(adb('exec-out','screencap','-p',b=True)); return Image.open(p).convert('RGB')
def open_(u): sh(f"am start -a android.intent.action.VIEW -d '{u}' {PKG}")
def nodes():
    for _ in range(4):
        sh('rm -f /sdcard/ui.xml; uiautomator dump /sdcard/ui.xml'); x=adb('shell','cat /sdcard/ui.xml')
        if '<node' in x: break
        time.sleep(1)
    o=[]
    for n in re.findall(r'<node [^>]*>',x):
        g=dict(re.findall(r'([\w-]+)="([^"]*)"',n)); b=list(map(int,re.findall(r'\d+',g['bounds'])))
        t=[g.get('text') or '',g.get('content-desc') or '']; o.append((t[0] or t[1],(b[0]+b[2])//2,(b[1]+b[3])//2,g.get('class','').split('.')[-1],g.get('checked'),b,t[1]))
    return [n for n in o if n[5][3]>n[5][1]]
def find(rx,N=None): return next((n for n in (N or nodes()) if re.fullmatch(rx,n[0]) or re.fullmatch(rx,n[6])),None)
def tap(rx,scroll=8,wait=1.5,quiet=False):
    last=None
    for i in range(scroll+1):
        N=nodes(); n=find(rx,N)
        if n: sh(f'input tap {n[1]} {n[2]}'); time.sleep(wait); return n
        k=[x[0] for x in N]
        if k==last: break
        last=k
        if scroll: sh('input swipe 540 1700 540 800 400'); time.sleep(1.2)
    if not quiet: print('NOT FOUND',rx,'on screen:',[n[0] for n in nodes() if n[0]][:25],flush=True)
    return None
def texts(): return [n[0] for n in nodes() if n[0]]
def fatal(): c=adb('logcat','-b','crash','-d'); return 'F DEBUG' in c or 'FATAL EXCEPTION' in c
def menu(what,wait=2): return tap('Menu|Main menu|More|Summit menu',0) and tap(what,6,wait)


# ---- servers: 18741 http, 18742 https with a certificate of its own, 18743 only once `again` is set, 18744 closes each connection
def log(port,what): REQUESTS.append((time.time(),str(port),what))
ART='<article><h1>A story about rain</h1>'+''.join(f'<p>Paragraph {i}. '+'Rain fell on the hills through the night and the river rose slowly, so the people of the village moved their boats to higher ground. '*5+'</p>' for i in range(8))+'<p><a href="/arrived?from=article">The next story</a></p></article>'
class Q(http.server.BaseHTTPRequestHandler):
    def log_message(s,*a): pass
    def do_GET(s):
        p=s.server.server_address[1]; log(p,s.path)
        if s.path=='/favicon.ico': s.send_response(404); s.send_header('Content-Length','0'); s.end_headers(); return
        b=('<!doctype html><meta name=viewport content="width=device-width"><title>%s</title>%s'%(('A story about rain',ART) if s.path.startswith('/article') else ('arrived','<h1>Arrived</h1><p>%s</p>'%s.path.replace('<','')))).encode()
        s.send_response(200); s.send_header('Content-Type','text/html; charset=utf-8'); s.send_header('Content-Length',str(len(b))); s.send_header('Cache-Control','no-store')
        if s.path.startswith('/otr'): s.send_header('Request-OTR','1')
        s.end_headers(); s.wfile.write(b)
class T(http.server.ThreadingHTTPServer): allow_reuse_address=True
class TLS(T):
    def get_request(s): c,a=super().get_request(); log(18742,'connect'); return CTX.wrap_socket(c,server_side=True,do_handshake_on_connect=False),a
    def handle_error(s,*a): pass
def serve():
    subprocess.run(['openssl','req','-x509','-newkey','rsa:2048','-nodes','-keyout',R+'/test.key','-out',R+'/test.crt','-days','2','-subj','/CN=wrong.example'],check=True,capture_output=True)
    global CTX
    CTX=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); CTX.load_cert_chain(R+'/test.crt',R+'/test.key')
    def reset():
        l=socket.create_server(('127.0.0.1',18744))
        while True:
            c,_=l.accept(); log(18744,'connect'); c.setsockopt(socket.SOL_SOCKET,socket.SO_LINGER,b'\1\0\0\0\0\0\0\0'); c.close()
    def late(): again.wait(); T(('127.0.0.1',18743),Q).serve_forever()
    for f in (T(('127.0.0.1',18741),Q).serve_forever,TLS(('127.0.0.1',18742),Q).serve_forever,reset,late): threading.Thread(target=f,daemon=True).start()

# Known faults: said, but no reason against a package.
OLD={'Firefox store: Close on the card':'#889','Chrome store: Close on the card':'#889'}
def ok(n,c,*a):
    if c is False and n in OLD: print('OLD ',n,OLD[n],*a,flush=True); return
    RES.append((n,c)); print({True:'OK  ',False:'BAD ',None:'????'}[c],n,*a,flush=True)
def pic(n):
    for i in range(3):
        try: return shot(n)
        except Exception: time.sleep(5)
    return shot(n)
def blobs(im,rgb,tol=10,least=30):
    """boxes of one colour, the biggest first; least in cells of 6x6"""
    m=None
    for ch,v in zip(im.split(),rgb):
        c=ch.point(lambda p,v=v:255 if abs(p-v)<=tol else 0); m=c if m is None else ImageChops.multiply(m,c)
    w,h=im.width//6,im.height//6; s=m.resize((w,h),Image.BOX).load(); seen=set(); out=[]
    for y in range(40,h-40):
        for x in range(w):
            if (x,y) in seen or s[x,y]<90: continue
            q=[(x,y)]; seen.add((x,y)); pts=[]
            while q:
                a,b=q.pop(); pts.append((a,b))
                for i,j in ((a+1,b),(a-1,b),(a,b+1),(a,b-1)):
                    if 0<=i<w and 40<=j<h-40 and (i,j) not in seen and s[i,j]>=90: seen.add((i,j)); q.append((i,j))
            if len(pts)>=least: X=[p[0] for p in pts]; Y=[p[1] for p in pts]; out.append((len(pts),min(X)*6,min(Y)*6,max(X)*6+6,max(Y)*6+6))
    return [b[1:] for b in sorted(out,reverse=True)]
def button(n,rgbs,t=25,least=30):
    """waits for a button of one of these colours: its box and picture"""
    end=time.time()+t
    while 1:
        im=pic(n)
        for c in rgbs:
            b=blobs(im,c,least=least)
            if b: return b[0],im
        if time.time()>end: return None,im
        time.sleep(1.5)
def press(b): sh(f'input tap {(b[0]+b[2])//2} {(b[1]+b[3])//2}'); return time.time()
def asked(path,since,t=12,port=''):
    end=time.time()+t
    while 1:
        n=[q for q in list(REQUESTS) if q[0]>=since and path in q[2] and port in q[1]]
        if n or time.time()>end: return len(n)
        time.sleep(.5)
def go(u,wait=4): t=time.time(); open_(u); time.sleep(wait); return t
def start(edit=None):
    sh(f'am force-stop {PKG}')
    if edit:
        p=json.loads(adb('shell',f'cat {D}/profile.json')); p.update(edit); open(R+'/own-profile.json','w').write(json.dumps(p)); adb('push',R+'/own-profile.json','/data/local/tmp/own-profile.json'); sh(f'cat /data/local/tmp/own-profile.json > {D}/profile.json')
    sh(f'am start -n {ACT}'); time.sleep(6)
def tor_pictures():
    # Tor tabs are black in pictures unless Settings allows them.
    f=f'/data/data/{PKG}/shared_prefs/settings.xml'; sh(f'am force-stop {PKG}'); x=adb('shell',f'cat {f}'); x=x if '</map>' in x else "<?xml version='1.0' encoding='utf-8' standalone='yes' ?>\n<map>\n</map>\n"
    if 'privateScreenshots' not in x: x=x.replace('</map>','    <boolean name="privateScreenshots" value="true" />\n</map>')
    open(R+'/own-set.xml','w').write(x); adb('push',R+'/own-set.xml','/data/local/tmp/own-set.xml'); sh(f'cat /data/local/tmp/own-set.xml > {f}; chown $(stat -c %u:%g {D}/profile.json) {f}; chmod 660 {f}; restorecon {f}'); start()
BLUE,OTR,TOR,TOR2,STORE=(47,111,181),(107,63,160),(125,70,152),(58,68,96),[(26,107,214),(59,130,246)]
CASES={}
def case(f): CASES[f.__name__]=f; return f
@case
def otr():
    # The profile's own list: the header alone asks only over https.
    lst=json.dumps([{'include':[f'http://o{i}.127.0.0.1.nip.io/*'],'exclude':[]} for i in '01']); open(R+'/own-otr.json','w').write(lst); adb('push',R+'/own-otr.json','/data/local/tmp/own-otr.json')
    sh(f'am force-stop {PKG}; cat /data/local/tmp/own-otr.json > {D}/request-otr.json; chown $(stat -c %u:%g {D}/profile.json) {D}/request-otr.json; restorecon {D}/request-otr.json'); start()
    for n,which in (('Visit Normally',1),('Visit Off the Record',0)):
        go(f'http://o{which}.127.0.0.1.nip.io:18741/otr?{L}{which}'); b,_=button(f'otr{which}',[OTR])
        if not b: ok('off the record: '+n,None,'the question did not come'); continue
        if which:
            # The other button only has a border: beside the filled one, or below it.
            im=pic('otr1'); w=im.width; x=b[2]+24+60 if b[2]+24+300<w-60 else None; r=(x,b[1],x+120,b[3]) if x else (b[0]+60,b[3]+32,b[0]+260,b[3]+32+b[3]-b[1])
        else: r=b
        t=press(r); n_=asked(f'/otr?{L}{which}',t); time.sleep(2); T=texts(); pic(f'otr{which}after'); ok('off the record: '+n,bool(n_) and (bool(which) or 'Off the record' in T),'requests',n_,[x for x in T if 'ecord' in x][:2])
@case
def errors():
    go('http://localhost:18743/again'); b,_=button('refused',[BLUE])
    if b: again.set(); time.sleep(1); t=press(b); n=asked('/again',t); ok('connection refused: Try Again',n>0,'requests',n)
    else: ok('connection refused: Try Again',None,'no page')
    for k,u,p in (('connection closed','http://localhost:18744/x','18744'),('bad certificate','https://localhost:18742/x','18742')):
        go(u); b,_=button(k.split()[-1],[BLUE])
        if not b: ok(k+': Try Again',None,'no page with a button'); continue
        time.sleep(3); t=press(b); n=asked('connect',t,8,p); ok(k+': Try Again',n>0,'connections',n)
    go('http://no-such-name.invalid/'); b,_=button('host',[BLUE])
    if b: press(b); time.sleep(4); c,_=button('host2',[BLUE]); ok('unknown host: Try Again',bool(c),'only that its page is there again after the press')
    else: ok('unknown host: Try Again',None,'no page')
@case
def httpsonly():
    start({'httpsOnly':True}); u=f'/arrived?https{L}'; t=go('http://h.127.0.0.1.nip.io:18741'+u); b,_=button('https',[BLUE],40); early=asked(u,t,0)
    if not b or early: ok('HTTPS-only: Continue',None,'no page' if not b else 'the http page loaded without a question')
    else: t=press(b); n=asked(u,t); ok('HTTPS-only: Continue',n>0,'requests',n)
    start({'httpsOnly':False})
@case
def warning():
    sh(f"am force-stop {PKG}; echo '||w.127.0.0.1.nip.io^$document' > {D}/ContentBlocker/my-filters.txt; chown $(stat -c %u:%g {D}/profile.json) {D}/ContentBlocker/my-filters.txt; restorecon {D}/ContentBlocker/my-filters.txt"); start()
    u=f'http://w.127.0.0.1.nip.io:18741/arrived?warn{L}'
    for n in ('Go Back','Visit This Site Anyway'):
        q=None
        for _ in range(12):
            t=go(u,6); q=find('Go Back')
            if q: break
            time.sleep(12)
        pic('warning')
        if not q: ok('blocked page: '+n,None,'no warning came'); continue
        t=time.time(); tap(n,0,3); k=asked(f'warn{L}',t,8 if n!='Go Back' else 3); gone=not find('Go Back'); ok('blocked page: '+n,gone and (k>0)==(n!='Go Back'),'requests',k,'warning gone' if gone else 'warning still there')
@case
def reader():
    go(f'http://localhost:18741/article?{L}',7); q=tap('Reader view',0,4,True)
    if not q: ok('reader view',None,'no button',[x for x in texts() if x][:8]); return
    b,_=button('reader',[(250,248,243),(35,38,33)],10,5000); ok('reader view: opens',bool(b))
    # "View original": the first line, at main's padding
    r=(b[0],b[1],0,0) if b else (0,280,0,0); t=time.time(); sh(f'input tap 260 {r[1]+24*3+20}'); n=asked(f'/article?{L}',t,8); time.sleep(2); gone=not blobs(pic('reader2'),(250,248,243),least=20000); ok('reader view: View original',n>0 or gone,'requests',n,'article view gone' if gone else 'still in reader view')
    go(f'http://localhost:18741/article?{L}b',7); tap('Reader view',0,4,True)
    for _ in range(6): sh('input swipe 540 1900 540 500 250'); time.sleep(.6)
    c=blobs(pic('reader3'),(40,105,73),60,4); 
    if not c: ok('reader view: a link in the article',None,'link not found'); return
    y=max(x[1] for x in c); r=min((x for x in c if abs(x[1]-y)<40),key=lambda x:x[0]); t=time.time(); sh(f'input tap {r[0]+30} {r[1]+10}'); n=asked('from=article',t); ok('reader view: a link in the article',n>0,'requests',n)
    q=tap('Leave Reader view',0,3,True); 
@case
def stores():
    for k,u in (('Firefox','https://addons.mozilla.org/en-US/firefox/addon/darkreader/'),('Chrome','https://chromewebstore.google.com/detail/ublock-origin-lite/ddkjiahejlhfcafbddmgiahcphecmpfh')):
        go(u,10); b,im=button('store'+k,STORE,60,60)
        if not b: ok(k+' store: Install Extension',None,'no card'); continue
        t=press(b); T=[]
        for _ in range(20):
            time.sleep(3); T=texts()
            if 'It can:' in T or any(re.match(r'Version \d',x) for x in T): break  # Summit's own question, not the page's
        else: T=[]
        pic('store'+k+'2'); ok(k+' store: Install Extension',bool(T),T[:7]); tap('Cancel|Not now|Don.t add',2,2,True)
        # The dialog may still be there: Cancel, left of its button. Then the small card at the top and its cross.
        time.sleep(2); c,_=button('store'+k+'3',STORE,15,40)
        if c and c[1]>700: sh(f'input tap {c[0]-150} {(c[1]+c[3])//2}'); time.sleep(3); c,_=button('store'+k+'3b',STORE,15,40); ok(k+' store: Cancel in the dialog',bool(c) and c[1]<700)
        if c: 
            y=(c[1]+c[3])//2; x=min(1050,c[2]+66); sh(f'input tap {x} {y}'); time.sleep(8); d=blobs(pic('store'+k+'4'),STORE[0],least=40) or blobs(pic('store'+k+'4'),STORE[1],least=40); ok(k+' store: Close on the card',not any(abs(e[1]-c[1])<30 for e in d))
        else: ok(k+' store: Close on the card',None,'no small card')
@case
def onion():
    tor_pictures(); go('http://duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion/',5); b,_=button('onion',[BLUE])
    if not b: ok('onion page: Open in a Tor Tab',None,'no page'); return
    press(b); time.sleep(5); T=texts(); pic('onion2'); ok('onion page: Open in a Tor Tab','Tor' in T and '.onion' not in ' '.join(T[:3]),[x for x in T if x][:6])
@case
def tor():
    tor_pictures(); menu('New Tor Tab',4); b,_=button('tor',[TOR],120)
    if b: 
        press(b); time.sleep(9); g=not blobs(pic('tor2'),TOR); ok('Tor page: Search',g)
    else: ok('Tor page: Search',None,'not connected in 2 minutes')
    sh('cmd connectivity airplane-mode enable'); start(); menu('New Tor Tab',4); c=None
    tall=lambda im,rgb:next((b for b in blobs(im,rgb,least=60) if 70<b[3]-b[1]<180 and b[2]-b[0]>200),None)
    def settings(n):
        time.sleep(3); T=texts(); pic('torset'); ok(n,any('ridge' in x or 'nowflake' in x for x in T),[x for x in T if x][:6]); tap('Done',0,3)
    for _ in range(20):
        time.sleep(3); c=[b for b in blobs(pic('trouble'),(201,166,242),60,3) if b[1]>1000 and b[0]<400]
        if c: break
    if c: b=min(c,key=lambda b:b[0]); sh(f'input tap {b[0]+70} {(b[1]+b[3])//2-12}'); settings('Tor page: the link to Tor settings')
    else: ok('Tor page: the link to Tor settings',None,'no such page')
    # Its process ends: the page that says that tor could not connect.
    n=[l.split()[1] for l in sh('ps -A').splitlines() if l.split() and l.split()[-1].startswith('libtor')]; print('    tor processes',n); [sh(f'kill -9 {x}') for x in n]
    a=b=None
    for turn in range(12):
        time.sleep(2); im=pic('torfail'); a,b=tall(im,TOR),tall(im,TOR2)
        if a and b: break
        # The buttons come after what tor said last, which can fill the screen.
        if turn>1: sh('input swipe 540 1700 540 700 300')
    if a and b:
        press(b); settings('Tor page: Tor Settings'); sh('input swipe 540 1700 540 700 300'); time.sleep(1); a=tall(pic('torfail2'),TOR)
        if a: press(a); time.sleep(2.5); ok('Tor page: Try Again',not tall(pic('torretry'),TOR2))
        else: ok('Tor page: Try Again',None,'button not found')
    else: ok('Tor page: Tor Settings and Try Again',None,'no failure page')
    sh('cmd connectivity airplane-mode disable'); time.sleep(8)
@case
def startpage():
    start(); menu('New Tab|New tab',3); N=[n for n in nodes() if n[0] and 330<n[2]<2150]; names=[]; 
    x=adb('shell','cat /sdcard/ui.xml'); P=[tuple(map(int,re.findall(r'\d+',g))) for g in re.findall(r'clickable="true"[^>]*bounds="([^"]*)"',x)]; P=[p for p in P if p[1]>300 and p[3]<2200 and p[2]-p[0]<1080]
    print('    start page:',[n[0] for n in N][:14],'pressable',len(P)); bad=[]
    for p in P[:14]:
        start(); menu('New Tab|New tab',3); a=texts(); press(p); time.sleep(4); b=texts(); (a!=b) or bad.append(p)
    ok('start page: every pressable place does something',(not bad) if P else None,'pressed',len(P[:14]),'without effect',bad)
serve()
adb('uninstall',PKG); r=subprocess.run(['adb','-s',SER,'install',APK],capture_output=True,text=True,timeout=300)
if 'Success' not in r.stdout: sys.exit('Not installed: '+(r.stdout+r.stderr)[-300:])
adb('root'); time.sleep(3); adb('wait-for-device')
if 'uid=0' not in sh('id'): sys.exit('This emulator gives no root: use an image without the Play Store')
print(re.findall(r'versionName=\S+',sh(f'dumpsys package {PKG}'))[:1],'pictures in',R,flush=True)
for p in (18741,18742,18743,18744): adb('reverse',f'tcp:{p}',f'tcp:{p}')
adb('logcat','-b','crash','-c'); sh(f'am start -n {ACT}'); time.sleep(12)
for n,f in CASES.items():
    if want and n not in want: continue
    try: f()
    except Exception as e: ok(n,None,'the test itself failed:',repr(e))
sh('cmd connectivity airplane-mode disable')
for p in (18741,18742,18743,18744): adb('reverse','--remove',f'tcp:{p}')
ok('no crash',not fatal()); b=[n for n,c in RES if c is False]; u=[n for n,c in RES if c is None]
print('Bad:',', '.join(b) or 'none','| not tried:',', '.join(u) or 'none',flush=True)
sys.exit(1 if b else 2 if u else 0)
