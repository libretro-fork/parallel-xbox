/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Original i386 controllers/readers; explicit kernel/CRI boundaries only. */
typedef unsigned u32;typedef unsigned char u8;
#include NGB_FAST_IO_FIXTURE
static void copy(u32 a,const u8*b,u32 n){for(u32 i=0;i<n;i++)((volatile u8*)a)[i]=b[i];}
static void zero(u32 a,u32 n){for(u32 i=0;i<n;i++)((volatile u8*)a)[i]=0;}
static void fail(u32 line){__asm__ volatile("int $0x80"::"a"(1),"b"(line%250+1));__builtin_unreachable();}
#define CHECK(x) do{if(!(x))fail(__LINE__);}while(0)
static u32 length(const char*s){u32 n=0;while(s[n])n++;return n;}
static int equal(const char*a,const char*b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static u32 current_id,cache_present,dvd_present,opens,closes,starts,mounts,deletes,dvd_deletes,bitmap_writes;
static u32 worker_pending,yields,member_opens,member_reads,member_closes,member_status;
static char last_query[128],last_mount[128],last_delete[128];
static char *name(u32 id){CHECK(id<206);return (char*)(0x5068a0+16*id+6);}
static u32 format(char*d,const char*f,const char*s){char *begin=d;while(*f){if(f[0]=='%'&&f[1]=='s'){while(*s)*d++=*s++;f+=2;}else *d++=*f++;}*d=0;return d-begin;}
static u32 __attribute__((stdcall)) find(const char*n,void*out){(void)out;copy((u32)last_query,(const u8*)n,length(n)+1);opens++;return ((n[0]=='d'&&dvd_present)||(n[0]=='z'&&cache_present))?0x1234:0xffffffff;}
static u32 __attribute__((stdcall)) closef(u32 h){CHECK(h==0x1234||h==0xffffffff);closes++;return 1;}
static u32 __attribute__((stdcall)) delete_file(const char*n){deletes++;copy((u32)last_delete,(const u8*)n,length(n)+1);if(n[0]=='d'){dvd_deletes++;return 0;}CHECK(n[0]=='z');u32 old=cache_present;cache_present=0;return old;}
static void security(void){}
static u32 worker(const char *source,unsigned short id){(void)source;CHECK(id==current_id);starts++;worker_pending=1;*(u32*)0xc06098=1;return 1;}
static u32 bitmap_write(u32 source,u32 size){CHECK(source==0xd526a0&&size==212);bitmap_writes++;return 1;}
static u32 tick(void){return 100;}
static u32 status(u32 id){CHECK(id==current_id);return 3;}
static u32 mount(u32 id,const char*n,u32 flags,u32 owner){CHECK(id==current_id&&!flags);CHECK(owner==0x600000+id*128);copy((u32)last_mount,(const u8*)n,length(n)+1);copy(owner+16,(const u8*)n,length(n)+1);mounts++;return 1;}
static void jump(u32 a,void*p){*(u8*)a=0xe9;*(u32*)(a+1)=(u32)p-a-5;}
static void read_pending(void){((void(*)(void))0x31fb10)();}
static void drain_readers(void){for(u32 i=0;i<4&&*(u32*)0xc060d8;i++)read_pending();CHECK(!*(u32*)0xc060d8);}
static u32 __attribute__((stdcall)) scheduler(u32 fiber){CHECK(fiber==0x123456);yields++;drain_readers();return 0;}
static u32 member_open(u32 id,u32 index){CHECK(id==current_id&&index==0);member_opens++;return 0x765432;}
static u32 member_sectors(u32 handle){CHECK(handle==0x765432);return 1;}
static u32 member_read(u32 handle,u32 sectors,u32 destination){CHECK(handle==0x765432&&sectors==1&&destination==0x650000);member_reads++;for(u32 i=0;i<2048;i++)((u8*)destination)[i]=(u8)(i^current_id);return 1;}
static u32 member_poll(u32 handle){CHECK(handle==0x765432);return member_status;}
static u32 member_close(u32 handle){CHECK(handle==0x765432);member_closes++;return 1;}
static void install_bodies(void){
 copy(0x31d420,query,sizeof query);copy(0x31fab0,register_path,sizeof register_path);copy(0x31fb10,reader,sizeof reader);
 copy(0x303430,select_a,sizeof select_a);copy(0x303590,select_b,sizeof select_b);copy(0x31ca40,remove_cache,sizeof remove_cache);
 copy(0x31c9b0,start_copy,sizeof start_copy);copy(0x327cf0,prefix,sizeof prefix);copy(0x31c9f0,finish_mount,sizeof finish_mount);
 copy(0x303790,finish_bitmap,sizeof finish_bitmap);copy(0x303700,copy_demo,sizeof copy_demo);copy(0x3032f0,current_room,sizeof current_room);
 copy(0x302b20,demo_controller,sizeof demo_controller);copy(0x302d60,controller_a,sizeof controller_a);copy(0x3031b0,controller_b,sizeof controller_b);
 copy(0x31d010,lazy_read,sizeof lazy_read);copy(0x31d2c0,lazy_poll,sizeof lazy_poll);copy(0x31cda0,direct_size,sizeof direct_size);
 copy(0x414460,z_format,sizeof z_format);copy(0x414848,root_format,sizeof root_format);copy(0x414870,z_file_format,sizeof z_file_format);
 copy(0x500000,load_img,sizeof load_img);*(u32*)0x500008=0x5068a0;*(u32*)0x44d430=0x600000;*(u32*)0x600000=0x500000;
 copy(0xbb6668,(const u8*)"d:\\",4);
 jump(0x36e249,format);jump(0x32add2,find);jump(0x32af30,closef);jump(0x379c29,security);jump(0x32b085,delete_file);
 jump(0x31c5a0,worker);jump(0x31cbe0,bitmap_write);jump(0x331870,mount);jump(0x329b27,tick);jump(0x331850,status);
 jump(0x32a293,scheduler);jump(0x331820,member_open);jump(0x331590,member_sectors);jump(0x330df0,member_read);jump(0x330e90,member_poll);jump(0x331540,member_close);
 copy(0x31c4f0,archive_name,sizeof archive_name);*(u32*)0xc060b0=0x31c4f0;
}
/* 0 native; 1 production candidate; 2 rejected shared-path-only mutant. */
static void recipe(u32 mode){
 copy(0x31d420,query,sizeof query);copy(0x31ca40,remove_cache,sizeof remove_cache);copy(0x303430,select_a,sizeof select_a);copy(0x303590,select_b,sizeof select_b);copy(0x302b20,demo_controller,sizeof demo_controller);
 copy(0x31fb05,z_padding,sizeof z_padding);*(u8*)0x414460=mode?'d':'z';
 if(mode==1){copy(0x31fb05,(const u8*)"z:\\%s.afs",10);*(u32*)0x31d453=0x31fb05;*(u32*)0x31ca59=0x31fb05;copy(0x302b2d,done,sizeof done);copy(0x303430,done,sizeof done);copy(0x303590,done,sizeof done);}
}
static void reset(u32 id){
 current_id=id;opens=closes=starts=mounts=deletes=dvd_deletes=bitmap_writes=worker_pending=yields=member_opens=member_reads=member_closes=0;member_status=2;
 zero(0x9c3148,0x500);*(u32*)(0x9c3148+4*id)=0x600000+id*128;zero(0x9c2528,0x40);*(u32*)0x9c2544=0xffffffff;
 zero(0xd526a4,206);*(u8*)(0xd526a4+84)=1;*(u32*)0xc060d8=0;*(u32*)0x44d450=0;*(u32*)0x44d440=0xffffffff;*(u32*)0xc06098=0;
 *(u32*)0x9570f0=0x123456;*(u32*)0xd21e4c=0;*(u32*)0xdb9904=0x610000;*(u32*)0x610008=0x610100;*(u32*)0x610104=0x620000;
 *(u32*)0x44b168=0x620000;*(u32*)0x44b16c=0;*(u32*)0x44b338=84;*(u8*)0x589760=0;*(u8*)0xdb9ad4=1;*(u8*)0xdb5a63=0x28;
 for(u32 a=0xda5678;a<0xdb19f8;a+=0x61c)*(u8*)a=3;
 const u8 list[12]={(u8)id,0,1,0,10,0,255,255,0,0,0,0};copy(0x620000,list,sizeof list);
}
static void register_name(const char*p,u32 id){__asm__ volatile("call *%2":"+c"(p),"+d"(id):"r"(0x31fab0):"eax","memory","cc");}
static u32 controller(u32 which){u32 out,argument=which==1?1:0x65;__asm__ volatile("call *%2":"=a"(out),"+d"(argument):"r"(which==0?0x302b20:which==1?0x302d60:0x3031b0):"ecx","memory","cc");return out;}
static u32 converge(u32 which){for(u32 i=0;i<16;i++){u32 busy=controller(which);if(worker_pending){cache_present=1;*(u32*)0xc06098=2;worker_pending=0;}drain_readers();if(!busy)return 1;}return 0;}
static u32 lazy_start(u32 id){u32 out;__asm__ volatile("push $0\npush $0x650000\npush %3\ncall *%2\nadd $12,%%esp":"=a"(out),"+S"(id):"r"(0x31d010),"r"("member.bin"):"ecx","edx","memory","cc");return out;}
static u32 direct_member_size(void){u32 out;const char *member="member.bin";__asm__ volatile("push $0\npush $92\ncall *%2\nadd $8,%%esp":"=a"(out),"+c"(member):"r"(0x31cda0):"edx","memory","cc");return out;}
static u32 lazy_finish(u32 slot){u32 out;__asm__ volatile("call *%2":"=a"(out),"+c"(slot):"r"(0x31d2c0):"edx","memory","cc");return out&255;}
void run(void){
 install_bodies();dvd_present=1;
 /* Execute original boot initialization stores. Only the warning-state MOV
  * source changes, EBX=1 to ESI=0; unrelated timers/opacity stay identical.
  * Explicit adapter returns at the next external call boundary. */
 copy(0x4148c8,one_float,sizeof one_float);
 for(u32 enabled=0;enabled<2;enabled++){
  copy(0x16b56f,warning_init,sizeof warning_init);
  *(u8*)0x16b5ac=0xc3;
  if(enabled)*(u8*)0x16b58b=0x35;
  u32 s=0,b=1;
  __asm__ volatile("call *%2":"+S"(s),"+b"(b):"r"(0x16b56f):"eax","ecx","edx","xmm0","memory","cc");
  CHECK(s==0&&b==1&&*(u32*)0x8daf60==!enabled);
  CHECK(!*(u32*)0x8daf20&&!*(u32*)0xbcdf54&&!*(unsigned short*)0xbcdf50);
  CHECK(*(u32*)0x8daf18==0x3f800000&&*(u32*)0x8daf70==30&&*(u32*)0x8daef4==2);
  /* The unchanged original inactive-return branch is exercised natively.
   * Active-path rendering has an explicit sentinel adapter, not a fake pass. */
  copy(0x1f60c0,warning_gate,sizeof warning_gate);
  const u8 active[]={0xb8,0x7b,0,0,0,0x5f,0x5e,0x5b,0x8b,0xe5,0x5d,0xc3};
  copy(0x1f60e3,active,sizeof active);
  CHECK(((u32(*)(void))0x1f60c0)()==(enabled?0:123));
 }
 /* Query and deletion retain native HDD meaning in both recipes. */
 for(u32 enabled=0;enabled<2;enabled++)for(cache_present=0;cache_present<2;cache_present++){
  recipe(enabled);
  for(u32 id=0;id<206;id++){reset(id);u32 result=((u32(*)(u32))0x31d420)(id);CHECK(result==cache_present&&opens==1&&closes==1&&last_query[0]=='z');char expected[32];format(expected,"%s.afs",name(id));CHECK(equal(last_query+3,expected));}
 }
 /* All three original outer controllers converge; native work completes itself. */
 for(u32 which=0;which<3;which++)for(u32 existing=0;existing<2;existing++){
  recipe(0);reset(which==0?85:83);cache_present=existing;CHECK(converge(which));CHECK(starts==1&&bitmap_writes==1&&cache_present);CHECK(*(u8*)(0xd526a4+current_id)==1);CHECK(!dvd_deletes);CHECK(deletes==existing);
  recipe(1);reset(which==0?85:83);cache_present=existing;CHECK(converge(which));CHECK(!starts&&!deletes&&!bitmap_writes);CHECK(cache_present==existing&&*(u8*)(0xd526a4+current_id)==0);
  recipe(2);reset(which==0?85:83);cache_present=existing;CHECK(!converge(which));CHECK(!starts&&dvd_deletes==16&&*(u8*)(0xd526a4+current_id)==0);
 }
 /* All outer exits still observe the native reader-pending barrier. */
 for(u32 which=0;which<3;which++){recipe(1);reset(which==0?85:83);char path[32];format(path,"d:\\%s.afs",name(current_id));register_name(path,current_id);CHECK(controller(which)==1);drain_readers();CHECK(controller(which)==0&&!starts&&!deletes);}
 /* Removal requests remain real Z deletions and native DVD remounts. */
 recipe(1);reset(83);cache_present=1;u32 id=83;__asm__ volatile("push $0\ncall *%1\nadd $4,%%esp":"+S"(id):"r"(0x31ca40):"eax","ecx","edx","memory","cc");drain_readers();CHECK(deletes==1&&!dvd_deletes&&!cache_present&&equal(last_delete,"z:\\cmn.afs")&&equal(last_mount,"d:\\cmn.afs"));
 /* No installed bitmap is fabricated: original lazy member readers mount DVD. */
 recipe(1);
 for(u32 i=0;i<206;i++){
  reset(i);zero(0x650000,2048);u32 slot=lazy_start(i);CHECK(slot==0&&yields==1&&mounts==1&&member_opens==1&&member_reads==1&&!member_closes);char expected[32];format(expected,"d:\\%s.afs",name(i));CHECK(equal(last_mount,expected));CHECK(*(u8*)(0xd526a4+i)==(i==84?1:0));CHECK(*(u32*)0x9c2548==0x765432);CHECK(lazy_finish(slot)==1&&!member_closes&&*(u32*)0x9c2548==0x765432);member_status=3;CHECK(!lazy_finish(slot)&&member_closes==1&&!*(u32*)0x9c2548);for(u32 j=0;j<2048;j++)CHECK(*(u8*)(0x650000+j)==(u8)(j^i));CHECK(!starts&&!deletes&&!bitmap_writes);if(i==92){CHECK(direct_member_size()==2048);CHECK(member_opens==2&&member_closes==2&&member_reads==1&&mounts==1&&!*(u32*)0x9c2548);}
 }
 /* Custom Z preference/fallback and T classification remain native. */
 for(u32 enabled=0;enabled<2;enabled++)for(cache_present=0;cache_present<2;cache_present++){
  recipe(enabled);reset(83);register_name("z:\\cmn.afs",83);drain_readers();CHECK(opens==1&&closes==1&&last_query[0]=='z'&&mounts==1);CHECK(equal(last_mount,cache_present?"z:\\cmn.afs":"d:\\cmn.afs"));CHECK(*(u8*)(0x9c354c+83)==(cache_present?2:3));
 }
 char custom[64]={0};copy((u32)custom,(const u8*)"t:\\custom.afs",14);reset(83);register_name(custom,83);CHECK(*(u8*)(0x9c354c+83)==0x84&&equal((char*)0x9c2908,custom));
 __asm__ volatile("int $0x80"::"a"(1),"b"(0));__builtin_unreachable();
}
__asm__(".global _start\n_start:\nmov $192,%eax\nmov $65536,%ebx\nmov $16711680,%ecx\nmov $7,%edx\nmov $50,%esi\nmov $-1,%edi\nxor %ebp,%ebp\nint $0x80\ncmp $65536,%eax\njne 1f\ncall run\n1:mov $1,%eax\nmov $2,%ebx\nint $0x80\n");
