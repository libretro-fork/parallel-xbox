import pathlib,subprocess,tempfile,os,shlex
root=pathlib.Path(__file__).resolve().parents[2]
u=(root/'ui/libretro.c').read_text();s=(root/'ui/libretro-state.c').read_text()
def brace(src,start):
 a=src.index(start);b=src.index('{',a);depth=1;i=b+1
 while depth:
  depth+=(src[i]=='{')-(src[i]=='}');i+=1
 return src[b+1:i-1]
runtime=(root/'patches/doa3/xemu-doa3-file-runtime.inc').read_text()
aggregate=brace(runtime,'bool xemu_doa3_fast_io_pending(')

def generate(u,s):
 save=brace(s,'bool lr_state_save(');load=brace(s,'bool lr_state_load(')
 save=save[:save.index('    LRStateHeader hdr;')];load=load[:load.index('    MigrationIncomingState *mis')]
 reset=brace(u,'static void lr_doa3_expansion_reset(');reset=reset[:reset.index('    DriveInfo *dvd')]
 stop=brace(u,'static void lr_stop_machine(');stop=stop[:stop.index('    lr_dma_iov_cache_clear();')]
 a=u.index('    case LR_CMD_SAVE:\n    case LR_CMD_LOAD:');b=u.index('    case LR_CMD_STOP:',a);command=u[a:b]
 # Keep guard at the true earliest state boundary, before load disk_newer and
 # before any buffer/RAM/patch/audio changes; use an observable continuation.
 assert '*disk_newer = false;' in brace(s,'bool lr_state_load(')[len(load):]
 assert u.index('xemu_doa3_ready_motion_cancel();',u.index('static void lr_doa3_expansion_reset('))<u.index('bdrv_drain_all_begin();',u.index('static void lr_doa3_expansion_reset('))
 return r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
enum{NGB_EMPTY_RESTORE_IDLE};static struct{unsigned phase;}lr_empty_restore;
/* NGB pending/transaction state are explicit preflight transport adapters. */
static bool ngb_pending;static bool ngb_ram_state_pending(void){return ngb_pending;}
static bool pending,file_pending,restoring;static unsigned mutations,errors,locks,step,closed,retired,cancelled,file_cancelled;
static bool xemu_doa3_ready_motion_pending(void){return pending;}
static bool xemu_doa3_file_pending(void){return file_pending;}
static bool xemu_doa3_retain_pending(void){return false;}
static bool xemu_doa3_motion_pending(void){return false;}
static bool xemu_doa3_expansion_pending(void){return false;}
static bool xemu_doa3_fast_io_pending(void){''' + aggregate + r'''}
static void xemu_doa3_file_cancel(void){assert(step==0||step==1);file_pending=false;file_cancelled++;step=2;}
static void xemu_doa3_ready_motion_cancel(void){assert(step==2);pending=false;cancelled++;step=3;}
static bool lr_state_restoring(void){return restoring;}
static void error_setg(void*p,const char*s){(void)p;(void)s;errors++;}
static void bql_lock(void){locks++;}static void bql_unlock(void){assert(locks);locks--;}
static void invalidate_doa3_patch(void){mutations++;}static void poll_guest_title(void){mutations++;}
static void vm_shutdown(void){step=1;}
static void lr_disk_close_async_media(void){assert(!pending&&!file_pending&&step==3);closed++;step=4;}
static bool lr_state(bool save){(void)save;mutations++;return true;}
enum{LR_CMD_SAVE,LR_CMD_LOAD};
static bool save_state(void*errp){''' + save + r''' mutations++;return true;}
static bool load_state(void*errp,bool*disk_newer){''' + load + r''' *disk_newer=false;mutations++;return true;}
static void reset(void){void*opaque=NULL;(void)opaque;''' + reset + r''' assert(!pending&&!file_pending);retired++;}
static void stop(void){''' + stop + r''' assert(!pending&&!file_pending&&closed);retired++;}
static bool command(int cmd){bool ok=true;switch(cmd){''' + command + r'''default:assert(0);}return ok;}
int main(void){
 bool newer=true;
 for(unsigned domain=0;domain<2;domain++){
  pending=domain==0;file_pending=domain==1;
  assert(!save_state(NULL)&&errors==domain*2+1&&!mutations);assert(!load_state(NULL,&newer)&&errors==domain*2+2&&newer&&!mutations);
  assert(!command(LR_CMD_SAVE)&&!locks&&!mutations);assert(!command(LR_CMD_LOAD)&&!locks&&!mutations);
  assert((domain==0?pending:file_pending)&&!cancelled&&!file_cancelled);
 }
 pending=file_pending=false;
 ngb_pending=true;assert(!save_state(NULL)&&!load_state(NULL,&newer)&&newer&&!mutations);ngb_pending=false;
 lr_empty_restore.phase=1;assert(!save_state(NULL)&&!load_state(NULL,&newer)&&newer&&!mutations);lr_empty_restore.phase=NGB_EMPTY_RESTORE_IDLE;
 assert(save_state(NULL)&&mutations==1);assert(load_state(NULL,&newer)&&!newer&&mutations==2);assert(command(LR_CMD_LOAD)&&mutations==6&&!locks&&file_cancelled==1);
 pending=file_pending=true;restoring=true;step=0;file_cancelled=0;reset();assert(pending&&file_pending&&!cancelled&&!file_cancelled&&!retired);restoring=false;reset();assert(!pending&&!file_pending&&cancelled==1&&file_cancelled==1&&retired==1);
 pending=file_pending=true;step=0;stop();assert(!pending&&!file_pending&&cancelled==2&&file_cancelled==2&&closed==1&&retired==2);
 return 0;
}
'''
base=generate(u,s)
mutants=[('ngb-save-guard',u,s.replace('if (ngb_ram_state_pending()) {','if (false) {',1)),('ngb-load-guard',u,s[:s.index('bool lr_state_load(')]+s[s.index('bool lr_state_load('):].replace('if (ngb_ram_state_pending()) {','if (false) {',1)),('ngb-transaction-guard',u,s.replace('if(lr_empty_restore.phase!=NGB_EMPTY_RESTORE_IDLE)','if(false)')),('save-guard',u,s.replace('if (xemu_doa3_fast_io_pending()) {','if (false) {',1)),('load-guard',u,s[:s.index('bool lr_state_load(')]+s[s.index('bool lr_state_load('):].replace('if (xemu_doa3_fast_io_pending()) {','if (false) {',1)),('command-guard',u.replace('if (xemu_doa3_fast_io_pending()) {','if (false) {'),s),('stop-cancel',u.replace('vm_shutdown();\n    xemu_doa3_file_cancel();\n    xemu_doa3_ready_motion_cancel();','vm_shutdown();\n    xemu_doa3_file_cancel();'),s),('stop-file-cancel',u.replace('vm_shutdown();\n    xemu_doa3_file_cancel();','vm_shutdown();'),s)]
for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
 with tempfile.TemporaryDirectory() as d:
  d=pathlib.Path(d)
  def run(text,negative=False):
   f=d/'test.c';f.write_text(text);exe=d/'test'
   subprocess.run([cc,'-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-Wall','-Wextra','-Werror',str(f),'-o',str(exe)],check=True)
   x=subprocess.run([str(exe)],capture_output=True);assert (x.returncode!=0 and b'assert' in x.stderr.lower()) if negative else x.returncode==0,(cc,x.returncode,x.stderr)
  run(base);print(cc,'actual lifecycle/state guards PASS',flush=True)
  for name,mu,ms in mutants:run(generate(mu,ms),True);print(cc,'killed',name,flush=True)
  for enabled in [0,1]:
   # Production ABI is independent of diagnostic compilation.
   f=d/'header.c';f.write_text('#include "'+str(root/'patches/doa3/xemu-doa3-ready-lifecycle.h')+'"\nbool xemu_doa3_ready_motion_pending(void){return true;}\nvoid xemu_doa3_ready_motion_cancel(void){}\nint main(void){xemu_doa3_ready_motion_cancel();return !xemu_doa3_ready_motion_pending();}')
   subprocess.run([cc,'-Wall','-Wextra','-Werror','-DDOA3_READY_DIAGNOSTIC='+str(enabled),str(f),'-o',str(d/'header')],check=True);subprocess.run([str(d/'header')],check=True)
