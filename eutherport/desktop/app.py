#!/usr/bin/env python3
"""EutherPort Desktop: native Qt Quick front end for local build and FTP."""
import argparse, json, os, shutil, sys, threading, time
from pathlib import Path
if sys.platform.startswith('linux') and os.environ.get('WAYLAND_DISPLAY'):
    os.environ.setdefault('QT_QPA_PLATFORM','wayland')
from PySide6.QtCore import QObject, Property, Signal, Slot, QUrl, QSettings, QStandardPaths, QTimer, QLockFile
from PySide6.QtGui import QDesktopServices, QIcon
from PySide6.QtWidgets import QApplication, QFileDialog
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtQuick import QQuickWindow
from PySide6.QtQuickControls2 import QQuickStyle
from core import Builder, Transfer, Cancelled, steam_folders

HERE=Path(__file__).resolve().parent
class Controller(QObject):
    changed=Signal(); event=Signal(str,int,int,str); finished=Signal(object,str)
    def __init__(self,bundle,cache,node):
        super().__init__();self.bundle=bundle;self.cache=cache;self.node=node
        self.settings=QSettings('Euther','EutherPortDesktop');found=steam_folders()
        self.data={'game':self.settings.value('game',found[0] if found else ''),'host':self.settings.value('host',''),
                   'port':str(self.settings.value('port','2121')),'workers':int(self.settings.value('workers',1)),
                   'language':self.settings.value('language','en'),'busy':False,'phase':'welcome','done':0,'total':0,
                   'detail':'','log':'','result':'','elapsed':0,'cache':str(cache),'backend':QApplication.platformName()}
        self.result=None;self.cancel=threading.Event();self.builder=None;self.thread=None;self.start_time=0;self.last_event=0
        self.event.connect(self.on_event);self.finished.connect(self.on_finished)
        self.timer=QTimer(self);self.timer.timeout.connect(self.tick);self.timer.start(1000)
        cache.mkdir(parents=True,exist_ok=True)
        self.logfile=cache/'desktop.log'
        self.lock=QLockFile(str(cache/'desktop.lock'));self.lock.setStaleLockTime(0)
        if not self.lock.tryLock(0):raise RuntimeError('EutherPort Desktop is already using this cache.')
    @Property('QVariantMap',notify=changed)
    def state(self):return self.data
    @Property(str,constant=True)
    def artwork(self):return QUrl.fromLocalFile(str(self.bundle/'obsidian-gate.png')).toString()
    @Property(str,constant=True)
    def titleFont(self):return QUrl.fromLocalFile(str(HERE/'title.ttf')).toString()
    @Property(str,constant=True)
    def music(self):return QUrl.fromLocalFile(str(self.bundle/'music.ogg')).toString()
    @Slot(str,str)
    def setValue(self,key,value):
        if key not in ('game','host','port','language','workers') or (self.data['busy'] and key!='language'):return
        self.data[key]=int(value) if key=='workers' else value;self.settings.setValue(key,self.data[key]);self.changed.emit()
    @Slot()
    def chooseGame(self):
        if self.data['busy']:return
        path=QFileDialog.getExistingDirectory(None,'Select Dark Messiah Single Player',self.data['game'] or str(Path.home()))
        if path:self.setValue('game',path)
    @Slot()
    def detect(self):
        if self.data['busy']:return
        found=steam_folders()
        if found:self.setValue('game',found[0])
        else:self.on_event('not-found',0,0,'')
    def report(self,phase,done,total,detail):
        now=time.monotonic()
        if done!=total and total and now-self.last_event<.12:return
        self.last_event=now;self.event.emit(phase,done,total,detail)
    @Slot(str,int,int,str)
    def on_event(self,phase,done,total,detail):
        old=self.data['phase'];self.data.update(phase=phase,done=done,total=total,detail=detail)
        if phase!=old or phase in ('error','built','delivered'):
            line=time.strftime('%H:%M:%S')+'  '+phase+('  '+detail if detail else '')+'\n'
            self.data['log']=(self.data['log']+line)[-30000:]
            with self.logfile.open('a',encoding='utf-8') as f:f.write(line)
        self.changed.emit()
    def launch(self,task):
        if self.data['busy']:return
        self.cancel=threading.Event();self.start_time=time.monotonic();self.data.update(busy=True,elapsed=0);self.changed.emit()
        def run():
            try:self.finished.emit(task(), '')
            except Cancelled:self.finished.emit(None,'cancelled')
            except Exception as e:self.finished.emit(None,str(e))
        self.thread=threading.Thread(target=run,daemon=False);self.thread.start()
    @Slot()
    def build(self):
        game=self.data['game'];workers=self.data['workers']
        if self.data['busy']:return
        self.result=None;self.data['result']=''
        def task():
            self.builder=Builder(self.bundle,self.cache,self.node,self.report,self.cancel,workers)
            return self.builder.build(game)
        self.launch(task)
    @Slot()
    def testFtp(self):
        if self.data['busy']:return
        host,port=self.data['host'],self.data['port']
        def task():
            self.report('connecting',0,0,host)
            with Transfer(self.report,self.cancel).connect(host,port) as f:f.pwd()
            self.report('connected',1,1,host)
        self.launch(task)
    @Slot()
    def transfer(self):
        if self.data['busy'] or not self.result:return
        result=self.result;host,port=self.data['host'],self.data['port']
        def task():Transfer(self.report,self.cancel).deliver(result,host,port)
        self.launch(task)
    @Slot()
    def stop(self):
        self.cancel.set()
        if self.builder:self.builder.stop()
        if self.data['busy']:self.on_event('stopping',0,0,'')
    @Slot(object,str)
    def on_finished(self,result,error):
        self.data['busy']=False;self.builder=None
        if error:self.on_event('stopped' if error=='cancelled' or self.cancel.is_set() else 'error',0,0,'' if self.cancel.is_set() else error)
        if result:self.result=result;self.data['result']=result['package']
        self.changed.emit()
    @Slot()
    def reveal(self):
        QDesktopServices.openUrl(QUrl.fromLocalFile(str(Path(self.data['result']).parent if self.data['result'] else self.cache)))
    @Slot()
    def tick(self):
        if self.data['busy']:self.data['elapsed']=int(time.monotonic()-self.start_time);self.changed.emit()
    def shutdown(self):
        self.stop()
        if self.thread:self.thread.join(timeout=25)
        self.lock.unlock()

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--bundle',type=Path);ap.add_argument('--cache',type=Path);ap.add_argument('--node');ap.add_argument('--screenshot',type=Path);ap.add_argument('--quit-after',type=int,default=0);args=ap.parse_args()
    QQuickStyle.setStyle('Basic')
    app=QApplication(sys.argv[:1]);app.setApplicationName('EutherPort Desktop');app.setOrganizationName('Euther');app.setDesktopFileName('eutherport-desktop')
    base=Path(sys.executable).parent if getattr(sys,'frozen',False) else HERE
    bundle=(args.bundle or base/'bundle').resolve()
    node=args.node or str(base/('node.exe' if os.name=='nt' else 'node'))
    if not Path(node).is_file():node=shutil.which('node') or node
    if not (bundle/'bundle.json').is_file():
        from PySide6.QtWidgets import QMessageBox
        QMessageBox.critical(None,'EutherPort Desktop','The compiler bundle is missing. Place the bundle folder next to the application.');return 2
    cache=args.cache or Path(QStandardPaths.writableLocation(QStandardPaths.StandardLocation.CacheLocation))
    control=Controller(bundle,cache,node);app.setWindowIcon(QIcon(str(bundle/'icon-master.png')))
    engine=QQmlApplicationEngine();engine.warnings.connect(lambda errors: print('\n'.join(e.toString() for e in errors),file=sys.stderr,flush=True));engine.rootContext().setContextProperty('bridge',control);engine.load(QUrl.fromLocalFile(str(HERE/'qml/Main.qml')))
    if not engine.rootObjects():return 3
    print('Qt platform:',app.platformName(),flush=True)
    if args.screenshot:
        def shot():engine.rootObjects()[0].grabWindow().save(str(args.screenshot))
        QTimer.singleShot(2000,shot)
    if args.quit_after:QTimer.singleShot(args.quit_after*1000,app.quit)
    app.aboutToQuit.connect(control.shutdown)
    return app.exec()
if __name__=='__main__':sys.exit(main())
