/* Verified entrance camera: exact sixth-native-frame elapsed/duration units. */
#ifndef XEMU_DOA3_MODE4_H
#define XEMU_DOA3_MODE4_H
#include "xemu-doa3-mode4-code.h"
#include "xemu-doa3-mode4-reset-code.h"
#define DOA3_MODE4_WRITES 40
#define DOA3_MODE4_BASE UINT32_C(0x3c29c0)
#define DOA3_MODE4_STRIDE UINT32_C(0xcc0)
typedef struct Doa3Mode4Write {
    uint32_t address;
    unsigned size;
    bool code;
    uint8_t bytes[15];
} Doa3Mode4Write;
typedef struct Doa3Mode4Plan {
    unsigned count;
    Doa3Mode4Write writes[DOA3_MODE4_WRITES];
} Doa3Mode4Plan;
static inline bool doa3_mode4_reset_profile(Doa3Read read,void *opaque,bool *installed)
{
    uint8_t call[6];bool native=true,owned=true;
    if(!read(opaque,0x2ad85,call,6))return false;
    native=!memcmp(call,doa3_mode4_reset_callers[0],6);
    owned=!memcmp(call,doa3_mode4_reset_callers[1],6);
    for(unsigned i=0;i<sizeof(doa3_mode4_reset_helpers)/sizeof(doa3_mode4_reset_helpers[0]);i++) {
        uint8_t bytes[15],before;unsigned n=doa3_mode4_reset_helpers[i].size;
        uint32_t a=doa3_mode4_reset_helpers[i].address;
        if(!read(opaque,a-1,&before,1)||before!=0xc3||!read(opaque,a,bytes,n))return false;
        for(unsigned j=0;j<n;j++){native&=bytes[j]==0x90;owned&=bytes[j]==doa3_mode4_reset_helpers[i].bytes[j];}
    }
    *installed=owned;return native||owned;
}
static inline bool doa3_mode4_reset_preparing(Doa3Read read,void *opaque,unsigned fps,bool *preparing)
{
    bool installed;
    if(!doa3_mode4_reset_profile(read,opaque,&installed))return false;
    uint8_t bytes[4];
    if(!read(opaque,DOA3_MODE4_MARKER,bytes,4))return false;
    uint32_t marker=doa3_fps_u32(bytes);
    bool retained=(marker&~UINT32_C(31))==DOA3_MODE4_MAGIC&&(marker&31);
    *preparing=!installed&&(fps==90||fps==120||retained);return true;
}
static inline bool doa3_mode4_u32(Doa3Read read, void *opaque, uint32_t address,
                           uint32_t *value)
{
    uint8_t bytes[4];
    if (!read(opaque,address,bytes,4)) return false;
    *value=doa3_fps_u32(bytes); return true;
}
/* The complete CALL epoch and marker identify the data's unit system. */
static inline bool doa3_mode4_profile(Doa3Read read, void *opaque, uint32_t *mask,
                               bool *installed)
{
    bool reset_installed;
    if(!doa3_mode4_reset_profile(read,opaque,&reset_installed))return false;
    uint32_t marker; uint8_t before;
    if (!read(opaque,DOA3_MODE4_MARKER-1,&before,1) || before!=0xc3 ||
        !doa3_mode4_u32(read,opaque,DOA3_MODE4_MARKER,&marker)) return false;
    *installed=marker!=UINT32_C(0x90909090);
    if (*installed && (marker & ~UINT32_C(31))!=DOA3_MODE4_MAGIC) return false;
    *mask=*installed ? marker & 31 : 0;
    for (unsigned i=0;i<sizeof(doa3_mode4_helpers)/sizeof(doa3_mode4_helpers[0]);i++) {
        uint8_t bytes[15];
        unsigned n=doa3_mode4_helpers[i].size;
        if (!read(opaque,doa3_mode4_helpers[i].address-1,&before,1) || before!=0xc3 ||
            !read(opaque,doa3_mode4_helpers[i].address,bytes,n)) return false;
        for (unsigned j=0;j<n;j++)
            if (bytes[j]!=(*installed ? doa3_mode4_helpers[i].bytes[j] : 0x90)) return false;
    }
    for (unsigned i=0;i<3;i++) {
        uint8_t bytes[6];
        if (!read(opaque,doa3_mode4_callers[i].address,bytes,6) ||
            memcmp(bytes,doa3_mode4_callers[i].bytes[*mask!=0],6)) return false;
    }
    return true;
}
static inline void doa3_mode4_canonical(uint32_t address,uint8_t *bytes,unsigned size)
{
    for(unsigned k=0;k<6;k++) {
        uint32_t v=0x2ad85+k;
        if(v>=address&&v-address<size)bytes[v-address]=doa3_mode4_reset_callers[0][k];
    }
    for(unsigned j=0;j<3;j++)for(unsigned k=0;k<6;k++) {
        uint32_t v=doa3_mode4_callers[j].address+k;
        if(v>=address && v-address<size)bytes[v-address]=doa3_mode4_callers[j].bytes[0][k];
    }
}
static inline bool doa3_mode4_supported(Doa3Read read, void *opaque)
{
    uint32_t mask; bool installed;
    if (!doa3_mode4_profile(read,opaque,&mask,&installed)) return false;
    for (unsigned i=0;i<sizeof(doa3_mode4_source)/sizeof(doa3_mode4_source[0]);i++) {
        uint8_t bytes[128];
        uint32_t a=doa3_mode4_source[i].address;
        unsigned n=doa3_mode4_source[i].size;
        if (!read(opaque,a,bytes,n)) return false;
        doa3_mode4_canonical(a,bytes,n);
        if (doa3_fps_fingerprint(bytes,n)!=doa3_mode4_source[i].hash) return false;
    }
    return true;
}
/* Mode4's selector-zero update owns its duration/elapsed counters directly.
 * +73C belongs to the preceding script VM and is not read by this update.
 * Retained branches remain coherent if the selector changes before checkpoint. */
static inline bool doa3_mode4_scene(Doa3Read read, void *opaque,
                                      bool *eligible, uint32_t *index)
{
    uint8_t state,flags[16],selector[2]; uint32_t phase,duration,elapsed;
    *eligible=false;
    if (!read(opaque,0x480b70,&state,1) || state>4) return false;
    if (state!=1) return true;
    if (!doa3_mode4_u32(read,opaque,0x4a0474,&phase) || phase>6) return false;
    if (phase!=0) return true;
    if (!doa3_mode4_u32(read,opaque,0x3c7ed8,index) || *index>=5) return false;
    uint32_t camera=DOA3_MODE4_BASE+*index*DOA3_MODE4_STRIDE;
    if (!read(opaque,camera+0xaf4,flags,16) || flags[0]>1) return false;
    if (!flags[0] || flags[3]!=4 || flags[6] || flags[14]) return true;
    if (!read(opaque,camera+0x806,selector,2)) return false;
    if (selector[0] || selector[1]) return true;
    if (!doa3_mode4_u32(read,opaque,camera+0x7fc,&duration) || !duration || duration>1800 ||
        !doa3_mode4_u32(read,opaque,camera+0x800,&elapsed) || elapsed>duration) return false;
    *eligible=true; return true;
}
static inline bool doa3_mode4_append(Doa3Mode4Plan *p,uint32_t a,const void *bytes,
                               unsigned n,bool code)
{
    if (p->count>=DOA3_MODE4_WRITES || n>15) return false;
    Doa3Mode4Write *w=&p->writes[p->count++];
    w->address=a;w->size=n;w->code=code;memcpy(w->bytes,bytes,n);return true;
}
static inline bool doa3_mode4_word(Doa3Mode4Plan *p,uint32_t a,uint32_t value,bool code)
{
    uint8_t bytes[4];for(unsigned i=0;i<4;i++)bytes[i]=value>>(8*i);
    return doa3_mode4_append(p,a,bytes,4,code);
}
/* A native-cadence preinstallation keeps this packet separate from the
 * 305-byte first camera adoption. It remains immutable through OFF and loads. */
static inline bool doa3_mode4_reset_plan(Doa3Read read,void *opaque,bool install,Doa3Mode4Plan *p)
{
    bool installed;p->count=0;
    if(!doa3_mode4_reset_profile(read,opaque,&installed))return false;
    if(installed||!install)return true;
    for(unsigned i=0;i<sizeof(doa3_mode4_reset_helpers)/sizeof(doa3_mode4_reset_helpers[0]);i++)
        if(!doa3_mode4_append(p,doa3_mode4_reset_helpers[i].address,
          doa3_mode4_reset_helpers[i].bytes,doa3_mode4_reset_helpers[i].size,true))return false;
    return doa3_mode4_append(p,0x2ad85,doa3_mode4_reset_callers[1],6,true);
}
static inline bool doa3_mode4_plan(Doa3Read read,void *opaque,unsigned fps,Doa3Mode4Plan *p)
{
    uint32_t oldmask,mask,index;bool installed;
    p->count=0;
    if (!doa3_mode4_profile(read,opaque,&oldmask,&installed)) return false;
    mask=oldmask;
    for(unsigned i=0;i<5;i++) {
        if (!(mask&(1u<<i)))continue;
        uint32_t camera=DOA3_MODE4_BASE+i*DOA3_MODE4_STRIDE,duration,elapsed;
        uint8_t mode;
        if (!read(opaque,camera+0xaf7,&mode,1) ||
            !doa3_mode4_u32(read,opaque,camera+0x7fc,&duration) || duration>1800 || duration%6 ||
            !doa3_mode4_u32(read,opaque,camera+0x800,&elapsed) || elapsed>1806) return false;
        if(mode!=4) {
            mask &= ~(1u<<i);
            if(!doa3_mode4_word(p,camera+0x7fc,duration/6,false) ||
               !doa3_mode4_word(p,camera+0x800,elapsed/6,false))return false;
        }
    }
    bool eligible=false;
    if ((fps==90 || fps==120) &&
        !doa3_mode4_scene(read,opaque,&eligible,&index)) return false;
    if (eligible && !(oldmask&(1u<<index))) {
        uint32_t camera=DOA3_MODE4_BASE+index*DOA3_MODE4_STRIDE,duration,elapsed;
        if(!doa3_mode4_u32(read,opaque,camera+0x7fc,&duration) || duration>300 ||
           !doa3_mode4_u32(read,opaque,camera+0x800,&elapsed) || elapsed>duration)return false;
        mask|=1u<<index;
        if(!doa3_mode4_word(p,camera+0x7fc,duration*6,false) ||
           !doa3_mode4_word(p,camera+0x800,elapsed*6,false))return false;
    }
    if(mask && !installed)
        for(unsigned i=0;i<sizeof(doa3_mode4_helpers)/sizeof(doa3_mode4_helpers[0]);i++)
            if(!doa3_mode4_append(p,doa3_mode4_helpers[i].address,
              doa3_mode4_helpers[i].bytes,doa3_mode4_helpers[i].size,true))return false;
    if(mask || installed)
        if(!doa3_mode4_word(p,DOA3_MODE4_MARKER,DOA3_MODE4_MAGIC|mask,true))return false;
    for(unsigned i=0;i<3;i++)
        if(!doa3_mode4_append(p,doa3_mode4_callers[i].address,
          doa3_mode4_callers[i].bytes[mask!=0],6,true))return false;
    return true;
}
#endif
