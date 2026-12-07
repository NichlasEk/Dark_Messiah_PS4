/* Real Vulkan integration test: visible/occluded counts, splitting and reuse. */
#include "sc2_d3d9v.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
static int module(const char *p, int ps) {
    FILE *f=fopen(p,"rb"); assert(f); fseek(f,0,SEEK_END); long n=ftell(f); rewind(f);
    uint32_t *b=malloc(n); assert(fread(b,1,n,f)==n); fclose(f);
    int id=d3dv_module(b,n/4,ps); free(b); assert(id>=0); return id;
}
static uint32_t result(int q) {
    uint32_t pixels=0xdeadbeef;
    for(int i=0;i<2000;i++) { int r=d3dv_query_result(q,&pixels,1); assert(r>=0);
        if(r==1) return pixels; usleep(1000); }
    fprintf(stderr,"query timed out\n"); abort();
}
int main(int argc,char **argv) {
    assert(argc==3); assert(d3dv_init()); assert(d3dv_query_supported());
    int rt=d3dv_cible(1,32,32,21,0), ds=d3dv_cible(2,32,32,80,1);
    assert(rt>=0 && ds>=0); d3dv_rt(rt); d3dv_ds(ds); d3dv_viewport(0,0,32,32,0,1);
    float pos[]={-1,-1,.5,1, 3,-1,.5,1, -1,3,.5,1};
    static unsigned char constants[D3DV_CONST_TAILLE];
    d3dv_dessin d={0}; d.vs=module(argv[1],0); d.ps=module(argv[2],1);
    d.topo=4; d.nombre=3; d.nattr=1; d.nflux=1;
    d.attr[0].vkfmt=109; d.flux[0].stride=16; d.flux[0].donnees=pos; d.flux[0].taille=sizeof pos;
    d.cvs=constants; d.cps=constants; d.cull=1; d.masque_couleur=15; d.zt=1; d.zf=4;
    int q=d3dv_query_create(); assert(q>=0);
    for(int repeat=0;repeat<3;repeat++) {
        d3dv_clear(0,NULL,3,0,1,0);
        assert(d3dv_query_issue(q,1)==0);
        assert(d3dv_dessiner(&d)==0);
        /* Force a submission and render-pass split inside one D3D query. */
        assert(d3dv_present(rt,NULL,NULL)==0);
        assert(d3dv_dessiner(&d)==0);
        assert(d3dv_query_issue(q,0)==0);
        /* Readback waits all fences; a later submission may reset those fences.
         * The completed query must remain ready after that reset. */
        unsigned char readback[32*32*4]; assert(d3dv_lire(rt,readback)==0);
        assert(d3dv_dessiner(&d)==0); assert(d3dv_present(rt,NULL,NULL)==0);
        uint32_t visible=result(q); printf("visible=%u\n",visible); assert(visible==2048);
        d3dv_clear(0,NULL,2,0,0,0); /* all incoming fragments fail depth */
        assert(d3dv_query_issue(q,1)==0); assert(d3dv_dessiner(&d)==0); assert(d3dv_query_issue(q,0)==0);
        uint32_t pending=0xdeadbeef;
        assert(d3dv_query_result(q,&pending,0)==0);
        assert(pending==0xdeadbeef); /* Never expose a stale result before submission. */
        uint32_t blocked=result(q); printf("occluded=%u\n",blocked); assert(blocked==0);
    }
    assert(d3dv_query_issue(q,1)==0); assert(d3dv_query_issue(q,0)==0); assert(result(q)==0);
    d3dv_query_destroy(q); assert(d3dv_query_result(q,NULL,0)==-1);
    puts("occlusion integration PASS");
}
