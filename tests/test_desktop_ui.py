"""Exercise real Qt Quick controls without contacting a console."""
import argparse,os,sys,time
from pathlib import Path
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'eutherport/desktop'))
from app import Controller,HERE
from PySide6.QtCore import QSettings,QUrl,QObject,QPoint,Qt
from PySide6.QtWidgets import QApplication
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtQuick import QQuickWindow
from PySide6.QtQuickControls2 import QQuickStyle
from PySide6.QtTest import QTest
ap=argparse.ArgumentParser();ap.add_argument('--bundle',required=True,type=Path);ap.add_argument('--cache',required=True,type=Path);a=ap.parse_args()
a.cache.mkdir(parents=True,exist_ok=True)
QQuickStyle.setStyle('Basic');app=QApplication([])
QSettings.setDefaultFormat(QSettings.IniFormat);QSettings.setPath(QSettings.IniFormat,QSettings.UserScope,str(a.cache/'settings'))
control=Controller(a.bundle.resolve(),a.cache.resolve(),'node');engine=QQmlApplicationEngine();engine.rootContext().setContextProperty('bridge',control)
errors=[];engine.warnings.connect(lambda e:errors.extend(x.toString() for x in e));engine.load(QUrl.fromLocalFile(str(HERE/'qml/Main.qml')))
assert engine.rootObjects(),errors
window=engine.rootObjects()[0];QTest.qWait(300)
def click(name):
 item=window.findChild(QObject,name);assert item is not None
 pos=item.mapToScene(item.boundingRect().center()).toPoint();QTest.mouseClick(window,Qt.LeftButton,Qt.NoModifier,pos);QTest.qWait(100)
click('languageSwedish');assert control.data['language']=='sv'
click('languageEnglish');assert control.data['language']=='en'
control.setValue('game',str(a.cache/'missing-game'));QTest.qWait(50);click('buildButton')
limit=time.monotonic()+45
while control.data['busy'] and time.monotonic()<limit:
 app.processEvents();time.sleep(.02)
assert not control.data['busy'],control.data;assert control.data['phase']=='error',control.data
assert not control.data['result'];assert window.findChild(QObject,'buildButton').property('enabled')
control.on_event('compile',12,65,'chunk_11.o');window.grabWindow().save(str(a.cache/'progress.png'))
assert not errors,errors
control.shutdown();print('PASS: native controls, EN/SV, real build failure, recovery and progress')
