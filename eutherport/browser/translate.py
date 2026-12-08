"""Pure Python browser entrypoint. Input DLLs have been restored/verified in JS."""
import os,sys,json
from pathlib import Path
work=Path(sys.argv[1]);sys.path.insert(0,str(work));os.environ['RECOMP_PURE_DECODER']='1'
from lift_darkmessiah import CORE_DLLS
from lift_x86 import discover_and_lift
from dm_hotpaths import apply
out=work/'out';out.mkdir(exist_ok=True)
print('@darkmessiah '+json.dumps(['lifting',0,len(CORE_DLLS)]),flush=True)
def progress(*args):
    print('@darkmessiah '+json.dumps(args),flush=True)
discover_and_lift([(work/'game'/rel,base) for rel,base in CORE_DLLS],out,64,progress=progress)
apply(out)
print('@darkmessiah '+json.dumps(['lifting',len(CORE_DLLS),len(CORE_DLLS)]),flush=True)
