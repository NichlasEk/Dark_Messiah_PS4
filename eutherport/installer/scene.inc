// Dark Messiah scene inside the provisioner's framebuffer renderer. The original
// video-out, QR and pad implementations remain shared with EutherPort.
namespace {
std::vector<uint32_t> background;
bool swedish = false;
const char* TvText(const char* en, const char* sv) { return swedish ? sv : en; }
}
void ToggleDarkMessiahLanguage() { swedish = !swedish; }
void LoadDarkMessiahScene(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return;
    background.resize(CracktroUi::kWidth * CracktroUi::kHeight);
    if (fread(background.data(), 4, background.size(), f) != background.size()) background.clear();
    fclose(f);
}

void CracktroUi::DrawFrameToBuffer(uint32_t* fb, const GameManifest& manifest, SharedProvisionerState& state) {
    const double t = frame_index_ / 60.;
    if (background.empty()) std::fill_n(fb, kWidth*kHeight, MakeBgra(5,12,13));
    else {
        for (int y=0; y<kHeight; ++y) {
            const int wave = static_cast<int>(2.7*std::sin(y*.036 + t*1.1) + 1.8*std::sin(y*.017 - t*.7));
            const uint32_t* src = background.data() + kWidth*y;
            auto* row = fb + kWidth*y;
            int left = std::max(0, -wave), right = std::max(0, wave);
            std::fill_n(row,left,src[0]);
            std::copy_n(src + right,kWidth-left-right,row + left);
            std::fill_n(row+kWidth-right,right,src[kWidth-1]);
        }
    }
    for (size_t i=0; i<70; ++i) {
        const auto& s = stars_[i];
        const int x = int((s.x+1)*kWidth*.5 + 13*std::sin(t*.38 + s.y*12));
        const int y = kHeight - int(std::fmod((s.y+1)*kHeight + t*(7+16*s.z),double(kHeight)));
        BlendRect(fb,x,y,2,2,MakeBgra(244,161,65),100);
    }
    // Original rune seal: an animated plasma disc, orbital ring and central blade.
    for (int y=-96;y<96;y+=2) for (int x=-96;x<96;x+=2) {
        const double r=std::sqrt(double(x*x+y*y));
        if(r>96)continue;
        const double a=std::atan2(double(y),double(x));
        const double plasma=.5+.5*std::sin(r*.09-t*1.6+2*std::sin(a*5+t));
        auto color=MakeBgra(6+int(23*plasma),24+int(56*plasma),20+int(40*plasma));
        if((r>86&&r<90)||(r>72&&r<74))color=MakeBgra(196,156,89);
        if((std::abs(x)<5&&y>-65&&y<47)||(std::abs(y-26)<3&&std::abs(x)<29))color=MakeBgra(246,227,180);
        FillRect(fb,1010+x,369+y,2,2,color);
    }
    std::lock_guard<std::mutex> lock(state.mu);
    const auto ivory=MakeBgra(248,236,202), aqua=MakeBgra(222,181,119);
    BlendRect(fb,55,225,735,305,MakeBgra(5,14,15),202);
    if (state.provisioning_done) {
        DrawText(fb,87,302,TvText("Game package ready", "Spelpaketet är klart"),3,ivory);
        DrawText(fb,87,372,TvText("Open Package Installer and select", "Öppna Package Installer och välj"),2,aqua);
        DrawText(fb,87,410,manifest.ready_package,2,ivory);
    } else {
        int step = std::min(7, 234 / std::max(1,qr_.size+8));
        FillRect(fb,83,257,(qr_.size+8)*step,(qr_.size+8)*step,0xffffffff);
        DrawQrCode(fb,83+2*step,257+2*step,step);
        DrawText(fb,335,284,TvText("Open in your browser", "Öppna i webbläsaren"),2,ivory);
        DrawText(fb,335,338,state.url,state.url.size()>25?1:2,aqua);
        DrawText(fb,335,394,TvText("Or use the IP address", "Eller använd IP-adressen"),2,ivory);
        const auto port=state.url.find(':',7);
        DrawText(fb,335,435,state.local_ip+(port==std::string::npos?"":state.url.substr(port)),2,aqua);
    }
    BlendRect(fb,55,567,1170,101,MakeBgra(5,14,15),220);
    std::string status=TvText("Select your game folder in the browser", "Välj din spelmapp i webbläsaren");
    if (state.phase==ProvisionerPhase::kReceivingFile) status=state.current_file;
    if (state.phase==ProvisionerPhase::kExtracting) status=state.status_message;
    if (state.phase==ProvisionerPhase::kBuildingFpkg) status=TvText("Building game package", "Monterar spelpaketet");
    if (state.phase==ProvisionerPhase::kComplete) status=TvText("Ready", "Klart");
    if (state.phase==ProvisionerPhase::kError) status=state.error_message;
    DrawText(fb,78,588,status.substr(0,51),2,ivory);
    DrawText(fb,959,588,state.audio_muted?TvText("Triangle: sound off", "Triangel: ljud av"):TvText("Triangle: sound on", "Triangel: ljud på"),1,aqua);
    DrawText(fb,959,610,swedish ? "Options: SV > EN" : "Options: EN > SV",1,aqua);
    const auto& v=state.verification;
    char verified[64];
    std::snprintf(verified,sizeof(verified),TvText("%zu / %zu files", "%zu / %zu filer"),v.verified_count,v.required_count);
    DrawText(fb,78,634,verified,1,aqua);
    const double progress=state.provisioning_done?1.:state.phase==ProvisionerPhase::kExtracting?state.progress:double(v.verified_count)/std::max<size_t>(1,v.required_count);
    FillRect(fb,258,632,932,6,MakeBgra(34,65,68));
    FillRect(fb,258,632,int(progress*932),6,aqua);
    const std::string scroll=TvText("EUTHERPORT  ·  DARK MESSIAH  ·  YOUR GAME. YOUR CONSOLE.  ·  BLADE & MANA ORIGINAL SOUNDTRACK  ·  THANK YOU TO ALL PLAYTESTERS!", "EUTHERPORT  ·  DARK MESSIAH  ·  DITT SPEL. DIN KONSOL.  ·  BLADE & MANA ORIGINAL SOUNDTRACK  ·  TACK TILL ALLA SPELTESTARE!");
    const int span=int(scroll.size())*8+1280;
    DrawText(fb,1280-int(std::fmod(t*48.,double(span))),694,scroll,1,ivory);
}
