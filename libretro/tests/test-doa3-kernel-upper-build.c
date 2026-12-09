#include <stdio.h>
#include <stdlib.h>
#include "../../patches/doa3/xemu-doa3-kernel-upper.h"
static bool readram(void *p,uint32_t a,void *b,size_t n){if(a<0x80000000u || (uint64_t)a+n>0x88000000u)return false;memcpy(b,(uint8_t *)p+a-0x80000000u,n);return true;}
int main(int argc,char **argv){uint8_t *r=malloc(128u<<20),image[4096];FILE *f;if(argc!=3)return 1;f=fopen(argv[1],"rb");if(!f||fread(r,1,128u<<20,f)!=(128u<<20))return 2;fclose(f);if(!doa3_kernel_upper_build(readram,r,image))return 3;f=fopen(argv[2],"wb");if(!f||fwrite(image,1,4096,f)!=4096)return 4;fclose(f);{size_t i;uint8_t rejected[4096];const uint32_t starts[]={0x1dc6c,0x1f899,0x1f93b,0x1e331};const unsigned sizes[]={450,129,116,99};unsigned j;for(j=0;j<4;j++)for(i=0;i<sizes[j];i++){r[starts[j]+i]^=1;if(doa3_kernel_upper_build(readram,r,rejected))return 5;r[starts[j]+i]^=1;} }free(r);return 0;}
