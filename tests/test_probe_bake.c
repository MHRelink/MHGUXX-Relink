// Standalone, optional cache prewarming and coverage check. No Vulkan or game process.
#include "probe_bake.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static bool active(void *ctx) { (void)ctx; return false; }
static void preview(void *ctx,const LrVolume *v) {
    (void)v;
    *(clock_t*)ctx=clock();
}
int main(int argc,char **argv) {
    if (argc!=7) { fprintf(stderr,"usage: bake ROMFS CACHE KIND MAP AREA NIGHT\n"); return 2; }
    LrArea a={(unsigned)atoi(argv[3]),(unsigned)atoi(argv[4]),(unsigned)atoi(argv[5]),(unsigned)atoi(argv[6])};
    char rel[128],src[4096];
    if (!lr_area_path(&a,rel)) return 2;
    snprintf(src,sizeof src,"%s/%s",argv[1],rel);
    LrVolume *v=malloc(sizeof *v);
    clock_t start=clock(), near=start;
    int result=lr_bake(&a,src,argv[2],v,active,preview,&near);
    if (result<LR_BAKED) { fprintf(stderr,"unavailable %s %d\n",rel,result); free(v); return 1; }
    unsigned blocked=0,colored=0;
    for (int y=0;y<LR_HEIGHT;y++) for (int z=0;z<LR_WIDTH;z++) for (int x=0;x<LR_WIDTH;x++) {
        uint8_t *p=v->field[0][y][z][x];
        if (p[3]<242) blocked++;
        if (p[0]+p[1]+p[2]>15) colored++;
        if (v->field[1][y][z][x][3]!=255) return 3;
    }
    printf("%s %d %.0f %.0f %.0f %.0f %.0f %.0f %u %u\n",rel,result,
        1000.*(near-start)/CLOCKS_PER_SEC,1000.*(clock()-start)/CLOCKS_PER_SEC,
        v->origin[0],v->origin[1],v->origin[2],v->spacing,blocked,colored);
    free(v);
    return colored ? 0 : 4;
}
