// Render the actual TV framebuffer for inspection without launching a console.
#include "cracktro_ui.h"
#include <cstdio>
namespace orbis_provisioner { void LoadDarkMessiahScene(const std::string&); void ToggleDarkMessiahLanguage(); }
int main(int argc,char** argv) {
    if(argc!=3 && argc!=4)return 2;
    using namespace orbis_provisioner;
    if(argc==4 && std::string(argv[3])=="sv") ToggleDarkMessiahLanguage();
    CracktroUi ui; SharedProvisionerState state; GameManifest manifest{};
    state.url="http://eutherport.local";state.local_ip="192.168.32.242";
    state.verification.required_count=150;manifest.ready_package="DarkMessiah-EutherPort-0.01.pkg";
    if(!ui.Init(state.url))return 3;
    LoadDarkMessiahScene(std::string(argv[1])+"/scene.bgra");
    for(int i=0;i<120;i++)if(!ui.RenderFrame(manifest,state))return 4;
    FILE* f=fopen(argv[2],"wb");if(!f)return 5;
    fprintf(f,"P6\n%d %d\n255\n",CracktroUi::kWidth,CracktroUi::kHeight);
    const uint32_t* pixels=ui.Framebuffer();
    for(int i=0;i<CracktroUi::kWidth*CracktroUi::kHeight;i++) {
        const unsigned char rgb[]={static_cast<unsigned char>(pixels[i]>>16),static_cast<unsigned char>(pixels[i]>>8),static_cast<unsigned char>(pixels[i])};
        if(fwrite(rgb,1,3,f)!=3){fclose(f);return 6;}
    }
    return fclose(f)?7:0;
}
