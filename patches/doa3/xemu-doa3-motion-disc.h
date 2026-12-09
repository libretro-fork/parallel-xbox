/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_MOTION_DISC_H
#define XEMU_DOA3_MOTION_DISC_H
#include "xemu-doa3-motion-bank.h"
/* Mounted-DVD-relative, read-only callback. No retained buffers or pointers. */
typedef bool (*Doa3MotionDiscRead)(void *,uint64_t,void *,unsigned);
typedef struct { uint32_t va,virtual_bytes,raw,raw_bytes; } Doa3MotionDiscSection;
typedef struct {
 Doa3MotionDiscRead read;void *opaque;uint64_t disc_bytes,file_offset;
 uint32_t file_bytes,count;Doa3MotionDiscSection sections[32];
} Doa3MotionDiscImage;
static inline uint32_t doa3_motion_disc_u32(const uint8_t *p)
{return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static inline uint64_t doa3_motion_disc_hash(uint64_t h,const uint8_t *p,unsigned n)
{for(unsigned i=0;i<n;i++)h=(h^p[i])*UINT64_C(1099511628211);return h;}
static inline bool doa3_motion_disc_read(Doa3MotionDiscImage *d,uint64_t at,void *out,unsigned n)
{return n&&at<=d->disc_bytes&&n<=d->disc_bytes-at&&d->read(d->opaque,at,out,n);}
static inline bool doa3_motion_disc_file_read(Doa3MotionDiscImage *d,uint32_t at,void *out,unsigned n)
{return at<=d->file_bytes&&n<=d->file_bytes-at&&doa3_motion_disc_read(d,d->file_offset+at,out,n);}
static inline bool doa3_motion_disc_va_read(void *opaque,uint32_t va,void *out,unsigned n)
{
 Doa3MotionDiscImage *d=opaque;
 if(!n)return false;
 for(unsigned i=0;i<d->count;i++){
  const Doa3MotionDiscSection *s=&d->sections[i];
  if(va<s->va)continue;
  uint32_t delta=va-s->va;
  if(delta<=s->raw_bytes&&n<=s->raw_bytes-delta)
   return doa3_motion_disc_file_read(d,s->raw+delta,out,n);
 }
 return false; /* BSS, ambiguous/overlapping sections and split requests refuse. */
}
static inline uint8_t doa3_motion_disc_lower(uint8_t c)
{return c>='A'&&c<='Z'?(uint8_t)(c+('a'-'A')):c;}
static inline int doa3_motion_disc_name_compare(const uint8_t *name,unsigned n)
{
 static const uint8_t wanted[]="default.xbe";
 for(unsigned i=0;i<n&&i<sizeof(wanted)-1;i++){
  int delta=(int)wanted[i]-(int)doa3_motion_disc_lower(name[i]);if(delta)return delta;
 }
 return n==sizeof(wanted)-1?0:n<sizeof(wanted)-1?1:-1;
}
/* At most 64 directory nodes, 32 section records and the existing bounded
 * motion source guards. This identifies the pristine source profile, not a
 * whole-disc authentication or an attestation of any future RAM allocation. */
static inline bool doa3_motion_disc_eligible(Doa3MotionDiscRead read,void *opaque,uint64_t disc_bytes)
{
 if(!read)return false;
 Doa3MotionDiscImage d={.read=read,.opaque=opaque,.disc_bytes=disc_bytes};
 uint8_t volume[2048],node[14],name[255];
 if(!doa3_motion_disc_read(&d,65536,volume,sizeof(volume))||
    memcmp(volume,"MICROSOFT*XBOX*MEDIA",20)||memcmp(volume+2028,"MICROSOFT*XBOX*MEDIA",20))return false;
 uint64_t root=(uint64_t)doa3_motion_disc_u32(volume+20)*2048;
 uint32_t root_bytes=doa3_motion_disc_u32(volume+24),at=0;
 if(root_bytes<14||root_bytes>8u*1024u*1024u||root>disc_bytes||root_bytes>disc_bytes-root)return false;
 bool found=false;uint32_t visited[64];
 for(unsigned step=0;step<64;step++){
  for(unsigned j=0;j<step;j++)if(visited[j]==at)return false;
  visited[step]=at;
  if(at>root_bytes-14||!doa3_motion_disc_read(&d,root+at,node,sizeof(node))||
     !node[13]||node[13]>root_bytes-at-14||!doa3_motion_disc_read(&d,root+at+14,name,node[13]))return false;
  int compare=doa3_motion_disc_name_compare(name,node[13]);
  if(!compare){
   d.file_offset=(uint64_t)doa3_motion_disc_u32(node+4)*2048;d.file_bytes=doa3_motion_disc_u32(node+8);
   if((node[12]&0x10)||d.file_bytes!=UINT32_C(0x3bf000)||
      d.file_offset>disc_bytes||d.file_bytes>disc_bytes-d.file_offset)return false;
   found=true;break;
  }
  unsigned child=node[compare<0?0:2]|(unsigned)node[compare<0?1:3]<<8;
  if(!child)return false;
  at=child*4;
 }
 if(!found)return false;
 uint8_t header[0x178],cert[0x1d0],record[56];
 if(!doa3_motion_disc_file_read(&d,0,header,sizeof(header))||memcmp(header,"XBEH",4)||
    doa3_motion_disc_u32(header+0x104)!=0x10000||
    doa3_motion_disc_hash(UINT64_C(14695981039346656037),header,sizeof(header))!=UINT64_C(0xbd74a5325706480f))return false;
 uint32_t header_bytes=doa3_motion_disc_u32(header+0x108),image_bytes=doa3_motion_disc_u32(header+0x10c);
 uint32_t cert_va=doa3_motion_disc_u32(header+0x118),table_va=doa3_motion_disc_u32(header+0x120);
 d.count=doa3_motion_disc_u32(header+0x11c);
 if(header_bytes<sizeof(header)||header_bytes>d.file_bytes||image_bytes>UINT32_MAX-0x10000||
    cert_va<0x10000||cert_va-0x10000>header_bytes||sizeof(cert)>header_bytes-(cert_va-0x10000)||
    !d.count||d.count>32||table_va<0x10000||table_va-0x10000>header_bytes||
    d.count*56>header_bytes-(table_va-0x10000))return false;
 if(!doa3_motion_disc_file_read(&d,cert_va-0x10000,cert,sizeof(cert))||
    doa3_motion_disc_u32(cert)!=sizeof(cert)||doa3_motion_disc_u32(cert+8)!=UINT32_C(0x54430001)||
    doa3_motion_disc_hash(UINT64_C(14695981039346656037),cert,sizeof(cert))!=UINT64_C(0x259c7ab4654aee48))return false;
 uint64_t table_hash=UINT64_C(14695981039346656037),image_end=UINT64_C(0x10000)+image_bytes;
 for(unsigned i=0;i<d.count;i++){
  if(!doa3_motion_disc_file_read(&d,table_va-0x10000+i*56,record,sizeof(record)))return false;
  table_hash=doa3_motion_disc_hash(table_hash,record,sizeof(record));
  Doa3MotionDiscSection *s=&d.sections[i];
  *s=(Doa3MotionDiscSection){doa3_motion_disc_u32(record+4),doa3_motion_disc_u32(record+8),
                            doa3_motion_disc_u32(record+12),doa3_motion_disc_u32(record+16)};
  if(s->va<0x10000||!s->virtual_bytes||(uint64_t)s->va+s->virtual_bytes>image_end||
     s->raw_bytes>s->virtual_bytes||s->raw<header_bytes||s->raw>d.file_bytes||s->raw_bytes>d.file_bytes-s->raw)return false;
  for(unsigned j=0;j<i;j++){
   const Doa3MotionDiscSection *p=&d.sections[j];
   if((uint64_t)s->va<p->va+(uint64_t)p->virtual_bytes&&(uint64_t)p->va<s->va+(uint64_t)s->virtual_bytes)return false;
   if(s->raw_bytes&&p->raw_bytes&&(uint64_t)s->raw<p->raw+(uint64_t)p->raw_bytes&&
      (uint64_t)p->raw<s->raw+(uint64_t)s->raw_bytes)return false;
  }
 }
 if(table_hash!=UINT64_C(0x1d0df98ca4299873))return false;
 Doa3MotionBankPlan plan;
 return doa3_motion_bank_plan(doa3_motion_disc_va_read,&d,UINT32_C(0x87800000),&plan)&&plan.count==3;
}
#endif
