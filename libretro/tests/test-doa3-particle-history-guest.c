/* Optional private original-code reference; this file contains no game bytes. */
/* ORIGINAL */
typedef struct HistoryReference {float y[60];U tail,head;} HistoryReference;
static HistoryReference reference[12];
static U history_random=0x9e3779b9;
static void private_history(void)
{
 copy((B*)0xdcf90,original_writer,sizeof(original_writer));
 copy((B*)0xdcdc0,original_maximum,sizeof(original_maximum));
 copy((B*)0x36ad78,original_bones,sizeof(original_bones));
 for(U rate=60;rate<=120;rate+=30){
  scope(rate);install_callers();zero((B*)0x865048,12*0xf8);zero((B*)reference,sizeof(reference));
  for(U frame=0;frame<rate*3;frame++){
   *(U*)0x1c3360=frame+5;
   for(U actor=0;actor<2;actor++)for(U joint=0;joint<6;joint++){
    history_random=history_random*1664525u+1013904223u;
    int value=(int)((history_random>>8)%3000)-1500;
    *(float*)(0x47e7d4+(actor*15+original_bones[joint])*32)=value*.001f;
   }
   int accepted=rate==60||(rate==90?((frame+5)%3!=0):((frame+5)%2==0));
   if(accepted)for(U actor=0;actor<2;actor++)for(U joint=0;joint<6;joint++){
    HistoryReference*r=&reference[actor*6+joint];
    r->y[r->head]=*(float*)(0x47e7d4+(actor*15+original_bones[joint])*32);
    r->head=(r->head+1)%60;if(r->head==r->tail)r->tail=(r->tail+1)%60;
   }
   frame_histories();
   for(U i=0;i<12;i++){
    HistoryReference*r=&reference[i],*actual=(HistoryReference*)(0x865048+i*0xf8);
    CHECK(r->head==actual->head&&r->tail==actual->tail);
    for(U j=0;j<60;j++)CHECK(bits(r->y[j])==bits(actual->y[j]));
    U cursor=r->head;float maximum=0.f;
    for(U j=0;j<60&&cursor!=r->tail;j++){
     if(r->y[cursor]>maximum)maximum=r->y[cursor];cursor=cursor?cursor-1:59;
    }
    float result=((float(__attribute__((regparm(1))) *)(int,int))0xdcdc0)(i,60);
    CHECK(bits(result)==bits(maximum));
   }
  }
 }
 output("PASS original i386 contact-history producer/maximum: exact ring words, cursors and authored stale-head scan at60/90/120\n");
}
