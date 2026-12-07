/* GPU check of the actual patched shader and PS4 atlas upload path.
 * Face ID in red, X/Y gradients in green/blue catch face and orientation errors. */
#include "sc2_d3d9v.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static int module(const char *p, int ps) {
    FILE *f=fopen(p,"rb"); assert(f); fseek(f,0,SEEK_END); long n=ftell(f); rewind(f);
    uint32_t *b=malloc(n); assert(fread(b,1,n,f)==n); fclose(f);
    int id=d3dv_module(b,n/4,ps); free(b); assert(id>=0); return id;
}
int main(int argc,char **argv) {
    assert(argc==3); assert(d3dv_init());
    int rt=d3dv_cible(1,8,8,21,0); assert(rt>=0); d3dv_rt(rt); d3dv_ds(-1); d3dv_viewport(0,0,8,8,0,1);
    /* Include three dummy mip levels in every face to exercise face stride. */
    unsigned char cube[6][(64+16+4+1)*4]; memset(cube,0xCC,sizeof cube);
    for(int f=0;f<6;f++) for(int y=0;y<8;y++) for(int x=0;x<8;x++) {
        unsigned char *p=&cube[f][(y*8+x)*4]; p[0]=20+f*35;p[1]=x*30;p[2]=y*30;p[3]=255;
    }
    int tex=d3dv_texture_niveaux(10,3,8,8,1,32,4,cube,sizeof cube,1); assert(tex>=0);
    assert(d3dv_texture_niveaux(10,3,8,8,1,32,4,cube,sizeof cube,1)==tex);
    float v[3][7]={{-1,-1,.5,1,0,0,0},{3,-1,.5,1,0,0,0},{-1,3,.5,1,0,0,0}};
    static unsigned char constants[D3DV_CONST_TAILLE]; d3dv_dessin d={0};
    d.vs=module(argv[1],0); d.ps=module(argv[2],1);d.topo=4;d.nombre=3;d.nattr=2;d.nflux=1;
    d.attr[0].vkfmt=109;d.attr[1].loc=1;d.attr[1].vkfmt=106;d.attr[1].offset=16;
    d.flux[0].stride=28;d.flux[0].donnees=v;d.flux[0].taille=sizeof v;
    d.cvs=constants;d.cps=constants;d.cull=1;d.masque_couleur=15;
    d.tex[0].source=D3DV_TEX_TEXTURE;d.tex[0].id=tex;d.tex[0].genre_shader=2;
    d.tex[0].adresse[0]=d.tex[0].adresse[1]=d.tex[0].adresse[2]=3;
    d.tex[0].mag=d.tex[0].min=2; // bilinear
    int checks=0;
    for(int f=0;f<6;f++) for(int point=0;point<5;point++) {
        float u=point==1?-.7f:point==2?.7f:point==3?-.9999f:point==4?.9999f:0;
        float t=point==1?.3f:point==2?-.3f:0;
        float rays[6][3]={{1,-t,-u},{-1,-t,u},{u,1,t},{u,-1,-t},{u,-t,1},{-u,-t,-1}};
        for(int i=0;i<3;i++)memcpy(&v[i][4],rays[f],12);
        assert(d3dv_dessiner(&d)==0);unsigned char out[8*8*4];assert(d3dv_lire(rt,out)==0);
        int green=lroundf(fminf(7,fmaxf(0,(u*.5f+.5f)*8-.5f))*30);
        int blue=lroundf(fminf(7,fmaxf(0,(t*.5f+.5f)*8-.5f))*30);
        unsigned char *p=&out[(4*8+4)*4];
        if(abs(p[0]-(20+f*35))>1 || abs(p[1]-green)>2 || abs(p[2]-blue)>2) {
            fprintf(stderr,"face=%d point=%d got=%d,%d,%d expected=%d,%d,%d\n",f,point,p[0],p[1],p[2],20+f*35,green,blue);return 1;
        }
        checks++;
    }
    printf("cube atlas PASS: %d face/orientation/bilinear edge checks\n",checks);
}
