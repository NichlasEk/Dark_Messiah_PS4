/* Browser compiler driver; uses the same resource layout as the PS4 runtime. */
#include "psbc_compile.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
int main(int argc,char **argv) {
    if(argc!=4)return 2;
    int pixel=atoi(argv[3]);
    FILE *f=fopen(argv[1],"rb");if(!f)return 3;
    fseek(f,0,SEEK_END);long size=ftell(f);rewind(f);
    if(size<20 || size>4*1024*1024 || size%4){fclose(f);return 4;}
    uint32_t *words=malloc((size_t)size);if(!words){fclose(f);return 5;}
    if(fread(words,1,size,f)!=(size_t)size){fclose(f);free(words);return 6;}fclose(f);
    PsbcCompileOptions options={0};
    options.target=PSBC_TARGET_PS4_BASE;
    options.stage=pixel?PSBC_STAGE_FRAGMENT:PSBC_STAGE_VERTEX;
    options.entrypoint="main";options.optimise=true;options.validate_resource_layout=true;
    options.uniform_binding_mask=pixel?0x8002:0x8001;options.texture_binding_mask=pixel?0x7ffc:0;
    PsbcShaderOutput output={0};
    PsbcResult result=psbc_compile_shader(words,size,&options,&output);free(words);
    if(result!=PSBC_RESULT_OK || !output.data || !output.size)return 7;
    f=fopen(argv[2],"wb");if(!f){psbc_free_output(&output);return 8;}
    int ok=fwrite(output.data,1,output.size,f)==output.size;
    if(fclose(f)!=0)ok=0;psbc_free_output(&output);return ok?0:9;
}
