/* SPDX-License-Identifier: GPL-2.0-or-later */
static bool ngb_ram_enable_bootstrap(void)
{return ngb_ram_requested&&ngb_ram_media&&MACHINE(qdev_get_machine())->ram_size==0x08000000;}
static bool ngb_ram_code_read(void *opaque,uint32_t a,void*out,size_t n)
{return n<=UINT_MAX&&guest_ram(opaque,a,out,(unsigned)n,false);}
static bool ngb_ram_source(CPUState*c,const NgbSourceSpan*s,bool reduced)
{return c&&ngb_source_match(ngb_ram_code_read,c,s,reduced);}
static bool ngb_ram_motion_source(CPUState*c)
{
 const NgbSourceSpan*spans[]={&ngb_source_motion_source_0,&ngb_source_motion_source_1,&ngb_source_motion_source_2,&ngb_source_motion_source_3,&ngb_source_motion_source_4,&ngb_source_motion_source_5,&ngb_source_motion_source_6,&ngb_source_motion_source_7,&ngb_source_motion_source_8};
 for(unsigned i=0;i<sizeof(spans)/sizeof(*spans);i++)if(!ngb_ram_source(c,spans[i],false))return false;
 return true;
}
static bool ngb_ram_state_bank_source(CPUState*c,bool reduced)
{
 uint8_t b[4];return ngb_ram_source(c,&ngb_source_bank_original_0,false)&&
 ngb_ram_source(c,&ngb_source_bank_original_1,reduced)&&guest_ram(c,0x44ba0c,b,4,false)&&
 ldl_le_p(b)==(reduced?0x23c3000:0x2472000);
}
static bool ngb_ram_bank_source(CPUState*c)
{return ngb_ram_state_bank_source(c,false)&&ngb_ram_motion_source(c)&&ngb_ram_kernel(c);}
static void ngb_ram_move_stop(const char*reason)
{error_report("NGB motion ownership refused: %s",reason);vm_stop(RUN_STATE_INTERNAL_ERROR);}
static void ngb_ram_bank_stop(CPUState*c,const char*reason)
{error_report("NGB bank ownership refused: %s",reason);vm_stop(RUN_STATE_INTERNAL_ERROR);cpu_loop_exit_noexc(c);}
static void ngb_ram_native_rollback_return(CPUState*c)
{
 if(!ngb_ram_rollback_pointer||!ngb_ram_bank_bound(c)||!ngb_ram_rollback_source(c))ngb_ram_bank_stop(c,"native-free-return-context");
 ngb_ram_rollback_pointer=0;ngb_ram_retry_original_bank(c,"original-native-after-free");
}
static bool ngb_ram_kernel(CPUState*c)
{
 uint8_t b[256];if(!ngb_read_guest(&X86_CPU(c)->env,0x80010000,b,64)||lduw_le_p(b)!=0x5a4d)return false;
 uint32_t nt=ldl_le_p(b+60);if(nt>4096||!ngb_read_guest(&X86_CPU(c)->env,0x80010000+nt,b,sizeof(b))||ldl_le_p(b)!=0x4550||lduw_le_p(b+24)!=0x10b)return false;
 uint32_t size=ldl_le_p(b+80),exp=ldl_le_p(b+120);if(size<4096||size>0x800000||exp>size-40||!ngb_read_guest(&X86_CPU(c)->env,0x80010000+exp,b,40))return false;
 uint32_t base=ldl_le_p(b+16),count=ldl_le_p(b+20),tab=ldl_le_p(b+28);
 if(base>166||count<=166-base||tab>size-4||166-base>(size-tab-4)/4||!ngb_read_guest(&X86_CPU(c)->env,0x80010000+tab+4*(166-base),b,4))return false;
 uint32_t rva=ldl_le_p(b);if(rva>=size||!ngb_read_guest(&X86_CPU(c)->env,0x3e14ec,b,4))return false;return ldl_le_p(b)==0x80010000+rva;
}

static bool ngb_reservation_identity(CPUX86State*e,uint32_t*out)
{
 CPUState*c;
 uint8_t h[0x178],cert[0x1dc],b[4];
 if(!first_cpu||e!=&X86_CPU(first_cpu)->env)return false;
 c=first_cpu;
 if(!ngb_ram_enable_bootstrap()||!ngb_read_guest(&X86_CPU(c)->env,0x10000,h,sizeof(h))||!ngb_read_guest(&X86_CPU(c)->env,0x10184,cert,sizeof(cert))||!ngb_fast_io_probe(h,sizeof(h),cert,sizeof(cert))||!ngb_ram_source(c,&ngb_source_wrap,false)||!ngb_ram_kernel(c)||!ngb_read_guest(&X86_CPU(c)->env,0x3e14ec,b,4))return false;
 *out=ldl_le_p(b);return true;
}

static bool ngb_ram_lower_owner(CPUState*c,uint32_t ptr){CPUX86State*e=&X86_CPU(c)->env;const uint32_t bytes=0x23c3000;if((ptr&4095)||ptr<0x80000000||ptr>0x84000000-bytes)return false;uint32_t first=ptr&0x7fffffff;uint8_t b[4];for(uint32_t off=0;off<bytes;off+=4096){uint32_t pa;if(!ngb_translate(e,ptr+off,true,&pa)||pa!=first+off||!ngb_physical_ram(pa,4096)||!guest_ram(c,0x83ff0000+((first+off)>>12)*4,b,4,false))return false;uint32_t pte=ldl_le_p(b);if((pte&0xfffff000u)!=pa||(pte&~UINT32_C(0xfffff260))!=3||!!(pte&0x200)!=(off+4096==bytes))return false;}return true;}

static bool ngb_ram_bank_bound(CPUState*c){CPUX86State*e=&X86_CPU(c)->env;uint8_t b[28];uint32_t pa;return e->regs[R_EBP]==ngb_ram_bank_frame&&e->regs[R_ESP]==ngb_ram_bank_sp+20&&e->cr[3]==ngb_ram_bank_cr3&&e->regs[R_EDI]==0xd21754&&!e->regs[R_EBX]&&!(e->hflags&HF_CPL_MASK)&&!e->segs[R_CS].base&&ngb_translate(e,ngb_ram_bank_frame-4,true,&pa)&&pa==ngb_ram_bank_pa+20&&guest_ram(c,ngb_ram_bank_frame-4,b,sizeof(b),false)&&!memcmp(b,ngb_ram_bank_surviving,sizeof(b));}

static bool ngb_ram_bank_commit(CPUState*c){
 CPUX86State*e=&X86_CPU(c)->env;uint32_t p,n,pa[3];uint8_t b[4];const uint32_t va[]={0x44ba0c,0x16769f,ngb_ram_bank_frame-4};const uint32_t native[]={0x2472000,0xaf000,0x2472000},owned[]={0x23c3000,0,0x23c3000};
 bool ok=ngb_ram_bank_source(c)&&ngb_ram_bank_bound(c)&&xemu_ngb_expansion_reservation(&p,&n)&&n==0xb0000&&xemu_ngb_kernel_allocation(p,n);Doa3StartupMemory m={.cpu=c};
 for(unsigned i=0;ok&&i<3;i++){ok=startup_read(&m,va[i],b,4)&&ldl_le_p(b)==native[i]&&ngb_translate(e,va[i],i!=1,&pa[i])&&ngb_physical_ram(pa[i],4)&&(pa[i]&4095)<=4092;for(unsigned j=0;ok&&j<m.tables;j++)if((pa[i]&~4095u)==m.table[j])ok=false;for(unsigned j=0;ok&&j<i;j++)if((pa[i]&~4095u)==(pa[j]&~4095u))ok=false;}
 if(ok)ok=pa[2]==ngb_ram_bank_pa+20;
 if(!ok)return false;
 for(unsigned i=0;i<3;i++){stl_le_p(b,owned[i]);if(address_space_write(&address_space_memory,pa[i],MEMTXATTRS_UNSPECIFIED,b,4)!=MEMTX_OK)g_assert_not_reached();}
 hwaddr phys=pa[1]&~4095u;MemoryRegionSection section=memory_region_find(get_system_memory(),phys,4096);g_assert(section.mr&&memory_region_is_ram(section.mr));ram_addr_t ram=memory_region_get_ram_addr(section.mr)+section.offset_within_region;tb_invalidate_phys_range(c,ram,ram+4095);memory_region_unref(section.mr);
 ngb_ram_reduced=true;return true;
}

static bool ngb_ram_rollback_source(CPUState *cpu)
{
 static const uint8_t wrapper[]={0xff,0x25,0x30,0x14,0x3e,0};
 uint8_t b[450];
 if(!cpu||!ngb_mm_context(&X86_CPU(cpu)->env)||
    !guest_ram(cpu,0x32a1a3,b,sizeof(wrapper),false)||memcmp(b,wrapper,sizeof(wrapper))||
    !guest_ram(cpu,0x3e1430,b,4,false)||ldl_le_p(b)!=0x8001e331||
    !guest_ram(cpu,0x3e14ec,b,4,false)||ldl_le_p(b)!=0x8001dc6c||
    !guest_ram(cpu,0x8001e331,b,99,false)||doa3_upper_hash(b,99)!=UINT64_C(0x1767e85d736ba5bb)||
    !guest_ram(cpu,0x8001dc6c,b,450,false)||doa3_upper_hash(b,450)!=UINT64_C(0x8bdab22d8437116b))return false;
 return true;
}

static bool ngb_ram_begin_native_rollback(CPUState *cpu,uint32_t pointer)
{
 CPUX86State *e=&X86_CPU(cpu)->env;uint32_t sp=e->regs[R_ESP],physical;
 if(!ngb_ram_bank_bound(cpu)||!ngb_ram_rollback_source(cpu)||!ngb_ram_lower_owner(cpu,pointer)||
    sp<8||!ngb_translate(e,sp-8,true,&physical)||physical!=ngb_ram_bank_pa+12)return false;
 uint8_t args[8];stl_le_p(args,0x32a152);stl_le_p(args+4,pointer);
 if(!ngb_ram_move_stack(cpu,sp-8,args,8))return false;
 ngb_ram_rollback_pointer=pointer;ngb_ram_bank_stage=4;

 e->regs[R_ESP]=sp-8;e->eip=0x32a1a3;
 cpu_loop_exit_noexc(cpu);
}

static void ngb_ram_retry_original_bank(CPUState *cpu,const char *reason)
{
 CPUX86State *e=&X86_CPU(cpu)->env;
 ngb_ram_bank_stage=2;e->regs[R_ECX]=0x2472000;e->regs[R_EDX]=0;e->regs[R_EAX]=UINT32_MAX;
 cpu_load_eflags(e,ngb_ram_bank_flags,~0u);e->eip=0x32a143;

 cpu_loop_exit_noexc(cpu);
}

static bool ngb_ram_bank_transport(CPUState*c,uint64_t pc){
 if(!ngb_ram_enable_bootstrap())return false;
 CPUX86State*e=&X86_CPU(c)->env;
 if(pc==0x32a14c){
  if(ngb_ram_bank_attempted||!xemu_ngb_expansion_active())return false;
  if(e->regs[R_EDI]!=0xd21754||e->regs[R_EBX]||e->regs[R_ESI]!=0x2472000)return false;
  uint32_t sp=e->regs[R_ESP],pa;uint8_t b[48];
  bool ok=e->regs[R_EBP]>=24&&sp==e->regs[R_EBP]-24&&ngb_ram_rollback_source(c)&&(sp&4095)<=4096-sizeof(b)&&!(e->hflags&HF_CPL_MASK)&&!e->segs[R_CS].base&&!e->segs[R_SS].base&&ngb_ram_bank_source(c)&&guest_ram(c,sp,b,sizeof(b),false)&&ngb_translate(e,sp,true,&pa)&&ngb_physical_ram(pa,sizeof(b));
  if(ok)ok=ldl_le_p(b)==0x2472000&&!ldl_le_p(b+4)&&ldl_le_p(b+8)==UINT32_MAX&&!ldl_le_p(b+12)&&ldl_le_p(b+16)==4&&ldl_le_p(b+20)==0x2472000&&ldl_le_p(b+28)==0x30e54f&&ldl_le_p(b+32)==0x2472000&&ldl_le_p(b+36)==UINT32_MAX&&!ldl_le_p(b+40)&&ldl_le_p(b+44)==4;
  if(!ok){return false;}
  ngb_ram_bank_frame=e->regs[R_EBP];ngb_ram_bank_sp=sp;ngb_ram_bank_cr3=e->cr[3];ngb_ram_bank_pa=pa;ngb_ram_bank_flags=cpu_compute_eflags(e);memcpy(ngb_ram_bank_surviving,b+20,28);
  uint32_t request=0x23c3000;stl_le_p(b,request);if(!ngb_ram_move_stack(c,sp,b,4))return false;
  ngb_ram_bank_attempted=true;ngb_ram_bank_stage=1;return true;
 }
 if(pc!=0x32a152||!ngb_ram_bank_stage||(ngb_ram_bank_stage>2&&ngb_ram_bank_stage!=4))return false;
 if(!ngb_ram_bank_bound(c)) {
  if(e->regs[R_EBP]==ngb_ram_bank_frame&&e->regs[R_ESP]==ngb_ram_bank_sp+20&&
     e->cr[3]==ngb_ram_bank_cr3&&e->regs[R_EDI]==0xd21754&&!e->regs[R_EBX])
   ngb_ram_bank_stop(c,"owned-native-return-binding-changed");
  return false;
 }
 if(ngb_ram_bank_stage==4){ngb_ram_native_rollback_return(c);return true;}
 uint32_t result=e->regs[R_EAX];
 if(ngb_ram_bank_stage==2){ngb_ram_bank_stage=3;return true;}
 if(!result){ngb_ram_bank_stage=2;e->regs[R_ECX]=0x2472000;e->regs[R_EDX]=0;e->regs[R_EAX]=UINT32_MAX;cpu_load_eflags(e,ngb_ram_bank_flags,~0u);e->eip=0x32a143;cpu_loop_exit_noexc(c);}
 if(!ngb_ram_lower_owner(c,result))ngb_ram_bank_stop(c,"post-success-owner-proof");
 if(!ngb_ram_bank_commit(c)) {
  if(!ngb_ram_begin_native_rollback(c,result))ngb_ram_bank_stop(c,"native-rollback-preflight");
  return true;
 }
 ngb_ram_bank_stage=3;return true;
}

static bool ngb_ram_move_bounds(CPUState*c,uint32_t*lo,uint32_t*hi,uint32_t*bank,uint32_t*end)
{
 uint32_t p,n;uint8_t b[16],v[4];if(!xemu_ngb_expansion_reservation(&p,&n)||n!=0xb0000||!xemu_ngb_kernel_allocation(p,n)||!guest_ram(c,0xd21754,b,8,false)||ldl_le_p(b+4)!=(ngb_ram_reduced?0x23c3000:0x2472000))return false;
 *bank=ldl_le_p(b);if(*bank<0x80000000||*bank>0x84000000-(ngb_ram_reduced?0x23c3000:0x2472000))return false;
 if(!guest_ram(c,0xdb9ab4,v,4,false))return false;
 *end=ldl_le_p(v);
 if(!guest_ram(c,0xdb9974,b,4,false)||ldl_le_p(b)!=*bank+0x36b000||!guest_ram(c,0xdb9984,b+4,4,false)||ldl_le_p(b+4)!=*bank+(ngb_ram_reduced?0x36b000:0x41a000))return false;
 *lo=0x80000000+p+4096;*hi=*lo+0xaf000;return *hi<=0x80000000+p+n;
}

static bool ngb_ram_move_stack(CPUState*c,uint32_t va,const uint8_t*b,unsigned n)
{
 CPUX86State*e=&X86_CPU(c)->env;uint32_t pa;if((va&4095)+n>4096||!ngb_translate(e,va,true,&pa)||!ngb_physical_ram(pa,n))return false;
 Doa3StartupMemory m={.cpu=c};uint8_t scratch[16];if(n>16||!startup_read(&m,va,scratch,n))return false;for(unsigned i=0;i<m.tables;i++)if((pa&~4095u)==m.table[i])return false;
 return address_space_write(&address_space_memory,pa,MEMTXATTRS_UNSPECIFIED,b,n)==MEMTX_OK;
}

static bool ngb_ram_move(CPUState*c,uint64_t pc)
{
 if(!ngb_ram_reduced)return false;
 CPUX86State*e=&X86_CPU(c)->env;uint32_t sp=e->regs[R_ESP];uint8_t b[16];
 if(pc!=0x16c4f0)return false;
 if((e->hflags&HF_CPL_MASK)||e->segs[R_CS].base||!guest_ram(c,sp,b,sizeof(b),false))return true;
 uint32_t caller=ldl_le_p(b),lo,hi,bank,end;
 bool request=pc==0x16c4f0&&ldl_le_p(b+4)==77&&(caller==0x168094||caller==0x1684ed);
 if(!request)return true;
 if(!ngb_ram_motion_source(c)||!ngb_ram_move_bounds(c,&lo,&hi,&bank,&end)){if(ngb_ram_move_seen)ngb_ram_move_stop("ownerbounds");return true;}
 if(request){
  if(ldl_le_p(b+8)!=bank+0x36b000||ldl_le_p(b+12)!=bank+(ngb_ram_reduced?0x36b000:0x41a000)){ngb_ram_move_stop("requestbounds");return true;}
  uint8_t replacement[8];stl_le_p(replacement,lo);stl_le_p(replacement+4,hi);
  if(!ngb_ram_move_stack(c,sp+8,replacement,8)){ngb_ram_move_stop("requeststack");return true;}
  ngb_ram_move_seen=true;return true;
 }
 return true;
}

static bool ngb_ram_exact_member(CPUState *c,uint64_t pc)
{
 if(!ngb_ram_reduced||!ngb_ram_move_seen||(pc!=0x16c60e&&pc!=0x16f9b4))return false;
 CPUX86State *e=&X86_CPU(c)->env;
 uint32_t flags=cpu_compute_eflags(e);
 if(!(flags&1))return false; /* Native acceptance already needs no extension. */
 uint32_t field=pc==0x16c60e?e->regs[R_EAX]:e->regs[R_EDI];
 if(field<0xdb33e4||field>=0xdb53c4||((field-0xdb33e4)&31))return false;
 uint8_t r[32];if(!guest_ram(c,field-4,r,sizeof(r),false))return false;
 uint32_t p,n;
 if(!xemu_ngb_expansion_reservation(&p,&n)||n!=0xb0000)return false;
 uint32_t lo=0x80000000+p+4096,hi=lo+0xaf000;
 if(ldl_le_p(r)!=lo)return false;
 uint32_t bank,end,checked_lo,checked_hi;
 if(!ngb_ram_motion_source(c)||!ngb_ram_move_bounds(c,&checked_lo,&checked_hi,&bank,&end)||
    checked_lo!=lo||checked_hi!=hi||!(flags&1)||(e->hflags&HF_CPL_MASK)||
    e->segs[R_CS].base||e->segs[R_SS].base) {
  ngb_ram_move_stop("exact-member-owner");return true;
 }
 if(!r[26]||r[28]||lduw_le_p(r+16)!=65535||lduw_le_p(r+18)!=65535||
    lduw_le_p(r+20)!=77||ldl_le_p(r+4)!=lo+0xa6800) {
  ngb_ram_move_stop("exact-member-record");return true;
 }
 uint32_t native_lo,native_hi;
 if(pc==0x16c60e){native_lo=e->regs[R_EDI];native_hi=e->regs[R_ESI];}
 else {
  uint8_t range[8];if(!guest_ram(c,0xdb5a20,range,8,false)) {
   ngb_ram_move_stop("exact-member-job");return true;
  }
  native_lo=ldl_le_p(range);native_hi=ldl_le_p(range+4);
  if(e->regs[R_ESI]!=field-4||e->regs[R_ECX]!=native_hi) {
   ngb_ram_move_stop("exact-member-worker-registers");return true;
  }
 }
 /* Prefix and post-common ranges retain their original semantics. */
 if(native_lo!=bank||native_hi!=end)return false;


 /* Re-execute the original JB with only its carry decision changed. No GPR,
  * stack, job range, payload, native completion or cleanup call is replaced. */
 cpu_load_eflags(e,flags&~1u,~0u);e->eip=(uint32_t)pc;
 cpu_loop_exit_noexc(c);
}

static bool ngb_ram_lower_graph_abandoned(bool unloading)
{
 if(!first_cpu)return false;
 if(unloading)return !runstate_is_running()&&first_cpu->stopped;
 CPUX86State *e=&X86_CPU(first_cpu)->env;
 return e->eip==0xfff0&&e->segs[R_CS].selector==0xf000&&
        e->segs[R_CS].base==0xffff0000&&!(e->cr[0]&(CR0_PE_MASK|CR0_PG_MASK))&&
        !e->cr[3];
}

static bool ngb_ram_unpublished_role(NgbUpperRole *role)
{
 if(!role||!first_cpu||xemu_ngb_kernel_pending()||
    ngb_reservation.state!=NGB_ALLOCATING||ngb_reservation.physical||!ngb_reservation.enabled||
    ngb_reservation.actual_ram_bytes!=0x08000000||ngb_ram_bank_attempted||
    ngb_ram_reduced||ngb_ram_move_seen)return false;
 uint8_t b[4];
 if(!ngb_retired_read(NULL,0x84010088,b,4))return false;
 uint32_t allocated=ldl_le_p(b);NgbUpperRole candidate={0};
 if(!allocated) {
  if(!ngb_kernel_role_attest(ngb_retired_read,NULL,&candidate))return false;
  *role=candidate;return true;
 }
 if(allocated!=NGB_COMMON_ROLE_BYTES/4096)return false;
 for(uint32_t pfn=0x4012;pfn<0x8000;pfn++) {
  if(!ngb_retired_read(NULL,0x83ff0000+pfn*4,b,4))return false;
  uint32_t pte=ldl_le_p(b);
  if((pte&0xfffff000)!=(pfn<<12)||(pte&~UINT32_C(0xfffff260))!=3)continue;
  candidate.physical=pfn<<12;
  if(!ngb_kernel_role_attest(ngb_retired_read,NULL,&candidate))return false;
  *role=candidate;return true;
 }
 return false;
}

bool ngb_ram_role_retire(uint32_t physical,uint32_t bytes,bool unloading)
{
 if(!first_cpu||(physical ? bytes!=NGB_COMMON_ROLE_BYTES : bytes!=0)||
    xemu_ngb_kernel_pending()||
    ((xemu_ngb_expansion_pending()||ngb_ram_bank_stage==1||ngb_ram_bank_stage==2||ngb_ram_bank_stage==4)&&
     !ngb_ram_lower_graph_abandoned(unloading))||
    (unloading&&runstate_is_running()))return false;
 uint32_t live=0,n=0;
 if(physical) {
  if(!xemu_ngb_expansion_reservation(&live,&n)||live!=physical||n!=bytes)return false;
 } else if(xemu_ngb_expansion_reservation(&live,&n))return false;
 NgbUpperRole role={physical};
 /* Reset callbacks may run after CR3 reset; this bounded alias reader is
  * admitted only by complete prior PDE/self-PD/kernel/pool/code attestation. */
 if(xemu_ngb_expansion_pending()) {
  if(physical||bytes||!ngb_ram_unpublished_role(&role))return false;

 } else if(!ngb_kernel_role_attest(ngb_retired_read,NULL,&role))return false;

 ngb_retiring=role;ngb_retiring_valid=true;
 ngb_ram_bank_stage=0;ngb_ram_bank_attempted=false;ngb_ram_rollback_pointer=0;
 ngb_ram_bank_frame=ngb_ram_bank_sp=ngb_ram_bank_cr3=ngb_ram_bank_pa=ngb_ram_bank_flags=0;
 memset(ngb_ram_bank_surviving,0,sizeof(ngb_ram_bank_surviving));
 ngb_ram_reduced=false;ngb_ram_move_seen=false;
 if(unloading)ngb_ram_disc=NULL;

 return true;
}

static bool ngb_ram_native_protection_source(CPUState *cpu)
{
 static const struct {uint32_t va;unsigned bytes;uint64_t hash;} spans[]={
  {0x8001e46a,68,UINT64_C(0x267517e8ef429572)},
  {0x8001e4ae,56,UINT64_C(0x4b8e740952c96488)},
  {0x8001e4e6,97,UINT64_C(0x942e2d26090cf36b)},
  {0x8001e75b,131,UINT64_C(0x310561e5b49a323e)}
 };
 uint8_t bytes[131],slot[4];
 if(!cpu||!ngb_ram_kernel(cpu)||
    !guest_ram(cpu,0x3e14f4,slot,4,false)||ldl_le_p(slot)!=0x8001e75b||
    !guest_ram(cpu,0x3e14f8,slot,4,false)||ldl_le_p(slot)!=0x8001e4e6)return false;
 for(unsigned i=0;i<4;i++)
  if(!guest_ram(cpu,spans[i].va,bytes,spans[i].bytes,false)||
     doa3_upper_hash(bytes,spans[i].bytes)!=spans[i].hash)return false;
 return true;
}

static bool ngb_ram_pointer_source(void *opaque,uint32_t offset,uint32_t *out)
{
 NgbPointerRuntime *p=opaque;uint8_t b[4];
 if(!p||!out||offset>NGB_COMMON_FILE_BYTES-4||
    lr_disk_read_metadata(p->disc,p->file+offset,b,4)<0)return false;
 *out=ldl_le_p(b);return true;
}

static bool ngb_ram_pointer_guest(void *opaque,uint32_t address,uint32_t *out)
{
 NgbPointerRuntime *p=opaque;uint8_t b[4];
 if(!p||!out||!guest_ram(p->cpu,address,b,4,false))return false;
 *out=ldl_le_p(b);return true;
}

static bool ngb_ram_pointer_context_for(CPUState *cpu,BlockBackend *disc,NgbPointerRuntime *out)
{
 if(!cpu||!out||!disc)return false;
 int64_t bytes=blk_getlength(disc);uint8_t b[2048];
 if(bytes<=0||lr_disk_read_metadata(disc,65536,b,sizeof(b))<0||
    memcmp(b,"MICROSOFT*XBOX*MEDIA",20)||memcmp(b+2028,"MICROSOFT*XBOX*MEDIA",20))return false;
 NgbIoDisc d={.read=doa3_motion_source_read,.opaque=disc,.bytes=bytes,
              .root=(uint64_t)ldl_le_p(b+20)*2048,.root_bytes=ldl_le_p(b+24)};
 uint64_t afs;uint32_t size;
 if(d.root_bytes<14||d.root_bytes>8u*1024u*1024u||d.root>d.bytes||
    d.root_bytes>d.bytes-d.root||!ngb_io_disc_file(&d,"demo.afs",&afs,&size)||size<24||
    !ngb_io_disc_read(&d,afs,b,24)||memcmp(b,"AFS\0",4)||ldl_le_p(b+4)<2)return false;
 uint32_t offset=ldl_le_p(b+16),length=ldl_le_p(b+20);
 if(length!=NGB_COMMON_FILE_BYTES||offset>size||length>size-offset)return false;
 *out=(NgbPointerRuntime){.cpu=cpu,.disc=disc,.file=afs+offset};return true;
}


static bool ngb_ram_native_jobs_idle(CPUState *cpu)
{
 uint8_t states[32];bool idle=true;
 for(unsigned i=0;i<32;i++) {
  if(!guest_ram(cpu,0xda5060+i*0x61c+0x618,&states[i],1,false))return false;
  if(states[i]!=3)idle=false;
 }
 return idle;
}

bool ngb_ram_state_enabled(void)
{return ngb_ram_enable_bootstrap()&&MACHINE(qdev_get_machine())->ram_size==0x08000000;}

bool ngb_ram_state_typed(void)
{return MACHINE(qdev_get_machine())->ram_size==0x08000000&&
 (xemu_ngb_kernel_ready()||xemu_ngb_kernel_pending()||xemu_ngb_expansion_pending()||
 xemu_ngb_expansion_active()||ngb_ram_bank_attempted||ngb_ram_reduced||ngb_ram_move_seen||
 (ngb_ram_media&&ngb_retiring_valid));}

bool ngb_ram_state_pending(void)
{return (ngb_ram_state_enabled()||ngb_ram_state_typed())&&(xemu_ngb_kernel_pending()||ngb_ram_bank_stage==1||ngb_ram_bank_stage==2||ngb_ram_bank_stage==4||ngb_retiring_valid||
 xemu_ngb_expansion_pending()||(ngb_ram_move_seen&&(!first_cpu||!ngb_ram_native_jobs_idle(first_cpu))));}

uint64_t ngb_ram_state_disc_bytes(void)
{int64_t n=ngb_ram_disc?blk_getlength(ngb_ram_disc):-1;return n>0?(uint64_t)n:0;}

static bool ngb_ram_state_lower(CPUState *cpu,const NgbExpansionState *s)
{
 if(!ngb_ram_native_protection_source(cpu))return false;
 uint32_t first=s->bank&0x7fffffff;
 for(uint32_t offset=0;offset<s->bank_bytes;offset+=4096) {
  uint32_t physical;uint8_t b[4];
  if(!ngb_translate(&X86_CPU(cpu)->env,s->bank+offset,true,&physical)||physical!=first+offset||
     !ngb_physical_ram(physical,4096)||!guest_ram(cpu,0x83ff0000+((first+offset)>>12)*4,b,4,false)||
     !ngb_lower_owner_pte(ldl_le_p(b),physical,offset+4096==s->bank_bytes,true))return false;
 }
 return true;
}

/* observed_slot is save-only: derive a slot from this complete proof rather
 * than acquiring a second record snapshot in the caller. NULL keeps restored
 * claims exact. disc is borrowed from the caller's retained mounted owner;
 * callers recheck media/generations before release or publication. No result
 * is published until pointer/source proof succeeds. */
static bool ngb_ram_state_memory(const NgbExpansionState *s,uint32_t *observed_slot,BlockBackend *disc)
{

 if(!disc||disc!=ngb_ram_disc||!ngb_xram_valid(s)||(observed_slot&&(s->common_slot||(s->flags&NGB_XRAM_COMMON_ACTIVE)))||
    !first_cpu||!ngb_ram_state_enabled()||runstate_is_running()||
    s->disc_bytes!=(uint64_t)blk_getlength(disc))return false;
 CPUState *cpu=first_cpu;CPUX86State *e=&X86_CPU(cpu)->env;uint32_t allocator;
 bool reduced=s->flags&NGB_XRAM_REDUCED;

 if(!ngb_mm_context(e)||!ngb_reservation_identity(e,&allocator)||!ngb_ram_motion_source(cpu)||
    !ngb_ram_state_bank_source(cpu,reduced)||!ngb_ram_native_jobs_idle(cpu))return false;
 Doa3StartupMemory memory={.cpu=cpu};NgbUpperRole role={s->physical};

 if(!ngb_kernel_role_attest(ngb_mm_read,&memory,&role)||!ngb_ram_state_lower(cpu,s))return false;
 uint8_t b[8];

 if(!guest_ram(cpu,0xd21754,b,8,false)||ldl_le_p(b)!=s->bank||ldl_le_p(b+4)!=s->bank_bytes||
    !guest_ram(cpu,0xdb9974,b,4,false)||ldl_le_p(b)!=s->bank+0x36b000||
    !guest_ram(cpu,0xdb9984,b,4,false)||ldl_le_p(b)!=s->bank+(reduced?0x36b000:0x41a000)||
    !guest_ram(cpu,0xdb9ab4,b,4,false)||ldl_le_p(b)!=s->bank+(reduced?0x23b2000:0x2461000))return false;
 uint8_t records[255*32];if(!guest_ram(cpu,0xdb33e0,records,sizeof(records),false))return false;

 uint32_t lo=s->physical?0x80000000+s->physical+4096:0,slot=0;
 for(unsigned i=0;i<255;i++) {
  const uint8_t *r=records+i*32;if(!r[26])continue;
  uint32_t start=ldl_le_p(r),end=ldl_le_p(r+4);
  bool upper=start>=0x84000000||end>0x84000000;
  bool common=lduw_le_p(r+20)==77;
  if(!upper&&!(reduced&&common))continue;
  if(!reduced||slot||start!=lo||end!=lo+0xa6800||r[28]||
     lduw_le_p(r+16)!=65535||lduw_le_p(r+18)!=65535||!common)return false;
  slot=i+1;
 }
 if(!observed_slot&&(slot!=s->common_slot||!!slot!=!!(s->flags&NGB_XRAM_COMMON_ACTIVE)))return false;

 /* Borrow the caller-retained backend only through the final graph read. */
 NgbPointerRuntime context;if(!ngb_ram_pointer_context_for(cpu,disc,&context))return false;

 bool valid=slot?ngb_common_restored_pointers(ngb_ram_pointer_source,ngb_ram_pointer_guest,&context,lo):
                 ngb_common_source_pointers(ngb_ram_pointer_source,&context);

 if(valid&&observed_slot)*observed_slot=slot;
 return valid;
}

static bool ngb_ram_state_save_quiet(void)
{
 return bql_locked()&&!current_cpu&&first_cpu&&first_cpu->stopped&&
    ngb_ram_state_enabled()&&!runstate_is_running()&&!ngb_mm_empty_installed&&
    !xemu_ngb_expansion_pending()&&xemu_ngb_kernel_ready()&&
    (ngb_ram_bank_stage==3 || (!ngb_ram_bank_stage&&!ngb_ram_bank_attempted&&
       !ngb_ram_reduced&&!ngb_ram_move_seen))&&!ngb_retiring_valid;
}
bool ngb_ram_state_save(NgbExpansionState *out)
{
 if(!out||!ngb_ram_state_save_quiet())return false;
 CPUState *cpu=first_cpu;BlockBackend *disc=ngb_ram_disc;
 uint64_t generation=xemu_ngb_retire_generation(),foreign_generation=xemu_doa3_retire_generation();
 const uint32_t before[]={ngb_ram_requested,ngb_ram_media,ngb_ram_reduced,
     ngb_ram_bank_attempted,ngb_ram_move_seen,ngb_ram_bank_stage};
 uint64_t media;
 if(!disc||!lr_disk_retain_metadata_owner(disc,&media))return false;
 NgbExpansionState s={.version=1,.flags=NGB_XRAM_MM_READY,.profile=0x5443000d,.revision=5,
   .disc_bytes=ngb_ram_state_disc_bytes(),.metadata_hash=UINT64_C(0x74cdd83f90cc9683)};
 uint32_t p,n;
 if(xemu_ngb_expansion_reservation(&p,&n)){s.flags|=NGB_XRAM_OWNED;s.physical=p;s.bytes=n;}
 if(ngb_ram_reduced)s.flags|=NGB_XRAM_REDUCED;
 uint8_t bytes[8];uint32_t observed_slot=0;
 bool valid=guest_ram(cpu,0xd21754,bytes,sizeof(bytes),false);
 if(valid) {
  s.bank=ldl_le_p(bytes);s.bank_bytes=ldl_le_p(bytes+4);
  valid=ngb_ram_state_memory(&s,&observed_slot,disc);
 }
 if(valid) {
  s.common_slot=observed_slot;
  if(observed_slot)s.flags|=NGB_XRAM_COMMON_ACTIVE;
  valid=ngb_xram_valid(&s)&&ngb_ram_native_jobs_idle(cpu);
 }
 uint32_t current_p=0,current_n=0;
 bool current_owned=xemu_ngb_expansion_reservation(&current_p,&current_n);
 const uint32_t after[]={ngb_ram_requested,ngb_ram_media,ngb_ram_reduced,
     ngb_ram_bank_attempted,ngb_ram_move_seen,ngb_ram_bank_stage};
 /* Every notified read precedes these final host/media checks. Successful
  * release is non-final while the independently attached DVD owner is live. */
 valid=valid&&ngb_ram_state_save_quiet()&&cpu==first_cpu&&disc==ngb_ram_disc&&
     ngb_mm_context(&X86_CPU(cpu)->env)&&
     generation==xemu_ngb_retire_generation()&&foreign_generation==xemu_doa3_retire_generation()&&
     !memcmp(before,after,sizeof(before))&&current_owned==!!(s.flags&NGB_XRAM_OWNED)&&
     current_p==s.physical&&current_n==s.bytes&&lr_disk_metadata_owner_current(disc,media);
 blk_unref(disc);
 if(!valid)return false;
 *out=s;return true;
}

bool ngb_ram_state_restore(const NgbExpansionState *saved)
{
 if(!saved)return false;
 /* Freeze the decoded claim across notified proof callbacks. */
 const NgbExpansionState claim=*saved;saved=&claim;
 xemu_ngb_retire_cancel();
 bool was_empty=ngb_mm_empty_installed;
 uint64_t generation=xemu_ngb_retire_generation(),foreign_generation=xemu_doa3_retire_generation();
 CPUState *cpu=first_cpu;BlockBackend *disc=ngb_ram_disc;uint64_t media;
 if(!bql_locked()||current_cpu||!cpu||!cpu->stopped||runstate_is_running()||
    !disc||!lr_disk_retain_metadata_owner(disc,&media))return false;
 bool valid=ngb_ram_state_memory(saved,NULL,disc);
 if(valid)valid=ngb_ram_native_jobs_idle(cpu);
 valid=valid&&ngb_ram_state_enabled()&&ngb_mm_context(&X86_CPU(cpu)->env)&&cpu==first_cpu&&cpu->stopped&&!current_cpu&&bql_locked()&&!runstate_is_running()&&
     disc==ngb_ram_disc&&generation==xemu_ngb_retire_generation()&&
     foreign_generation==xemu_doa3_retire_generation()&&lr_disk_metadata_owner_current(disc,media);
 blk_unref(disc);
 if(!valid)return false;
 if(was_empty) {
  if(!ngb_empty_mm_v5_maps(saved,generation,foreign_generation))return false;
  ngb_mm_empty_installed=ngb_mm_cleanup_state=false;
  ngb_mm_ready_state=true;ngb_mm_pending_state=false;xemu_ngb_mm_init_entry=0;
 } else {
  ngb_mm_ready_state=true;ngb_mm_pending_state=false;ngb_mm_set_entry(0);
  if(!xemu_ngb_expansion_restore(saved->physical,saved->bytes)) {
   ngb_mm_ready_state=false;return false;
  }
 }
 ngb_ram_bank_stage=3;ngb_ram_bank_attempted=true;ngb_ram_rollback_pointer=0;
 ngb_ram_bank_frame=ngb_ram_bank_sp=ngb_ram_bank_cr3=ngb_ram_bank_pa=ngb_ram_bank_flags=0;
 memset(ngb_ram_bank_surviving,0,sizeof(ngb_ram_bank_surviving));
 ngb_ram_reduced=!!(saved->flags&NGB_XRAM_REDUCED);ngb_ram_move_seen=ngb_ram_reduced;
 ngb_retiring=(NgbUpperRole){0};ngb_retiring_valid=false;
 return true;
}
