'use strict';
const strings={
sv:{siegeIntro:'Försvara katedralen medan smedjan arbetar. Byggfaser väcker ny magi; överföringen sker automatiskt.',siegePlay:'Spela medan du väntar ↗',edition:'EN NY PORT TILL ASHAN',intro:'Ditt spel. Din konsol.<br>Ett nytt sätt att kliva in i mörkret.',local:'LOKAL FÖRBEREDELSE',select:'Välj din spelmapp',help:'Välj Dark Messiah Might and Magic Single Player från din egen PC-installation. Första bygget kan ta tiotals minuter; låt sidan vara öppen.',choose:'Välj spelmapp <span>↗</span>',privacy:'Spelet byggs på din dator och överförs direkt till din PS4 över ditt lokala nätverk.',development:'Speltestversion · Hela kampanjen är ännu inte verifierad. Spara ofta och rapportera problem.',footer:'BYGGT FÖR SPELARE. DRIVET AV NYFIKENHET.',play:'Spela musik',pause:'Pausa musik',checking:'Kontrollerar och förbereder spelkod…',ready:'Alla tre moduler är återställda och verifierade.',missing:'Filen saknas',unsupported_version:'Den här filversionen stöds ännu inte.',invalid_pe:'Filen är inte en giltig spelmodul.',duplicate_path:'Flera filer har samma sökväg.',invalid_profile:'Återställningsprofilen är ogiltig.',restore_mismatch:'Kontrollsumman efter återställning stämmer inte.',network:'Kunde inte läsa återställningsprofilen.',verified:'återställd och verifierad',audio_error:'Musiken kunde inte spelas.'},
en:{siegeIntro:'Defend the cathedral while the forge works. Build phases awaken new magic; transfer happens automatically.',siegePlay:'Play while you wait ↗',edition:'A NEW GATEWAY TO ASHAN',intro:'Your game. Your console.<br>A new way into the darkness.',local:'LOCAL PREPARATION',select:'Choose your game folder',help:'Select Dark Messiah Might and Magic Single Player from your own PC installation. The first build can take tens of minutes; keep this page open.',choose:'Choose game folder <span>↗</span>',privacy:'The game is built on your computer and transferred directly to your PS4 over your local network.',development:'Playtest build · The full campaign has not been verified yet. Save often and report issues.',footer:'BUILT FOR PLAYERS. POWERED BY CURIOSITY.',play:'Play music',pause:'Pause music',checking:'Checking and preparing game code…',ready:'All three modules restored and verified.',missing:'Missing file',unsupported_version:'This file version is not supported yet.',invalid_pe:'This is not a valid game module.',duplicate_path:'Multiple files have the same path.',invalid_profile:'Invalid restoration profile.',restore_mismatch:'Restored file checksum does not match.',network:'Could not load the restoration profile.',verified:'restored and verified',audio_error:'Could not play music.'}};
let lang='sv';try{lang=localStorage.getItem('eutherport_lang')==='en'?'en':'sv';}catch{}
const $=id=>document.getElementById(id);let statusKey='',detail='',rows=[],liveMessage=null;
let siege=null;
try{siege=new Siege.View($('siege-dialog'),()=>dispatchEvent(new Event('siege-visibility')));}catch(e){console.warn('Minigame unavailable',e);$('open-siege').hidden=true;}
$('open-siege').onclick=()=>siege?.open();
function gameCall(fn){try{if(siege)fn(siege);}catch(e){console.warn('Minigame observer:',e);}}
function text(){return strings[lang];}
function render(){document.documentElement.lang=lang;document.querySelectorAll('[data-i18n]').forEach(el=>{el.innerHTML=text()[el.dataset.i18n];});for(const l of ['sv','en'])$(l).setAttribute('aria-pressed',String(l===lang));$('status').textContent=(liveMessage?liveMessage[lang==='sv'?0:1]:(text()[statusKey]||''))+(detail?' '+detail:'');$('results').replaceChildren(...rows.map(path=>{const el=document.createElement('li');el.textContent=path+' — '+text().verified;return el;}));updateAudio();gameCall(game=>game.setLanguage(lang));}
for(const l of ['sv','en'])$(l).onclick=()=>{lang=l;try{localStorage.setItem('eutherport_lang',l);}catch{}render();};

$('folder').onchange=async()=>{
 const selection=Array.from($('folder').files);if(!selection.length)return;
 $('folder').disabled=true;rows=[];statusKey='';detail='';gameCall(game=>game.beginBuild());
 const started=performance.now();
 const clock=setInterval(()=>{$('elapsed').textContent=Math.floor((performance.now()-started)/60000)+' min '+Math.floor((performance.now()-started)/1000)%60+' s';},1000);
 const report=(sv,en,fraction)=>{liveMessage=[sv,en];gameCall(game=>game.progress(sv,en));$('progress').hidden=fraction===undefined;if(fraction===null)$('progress').removeAttribute('value');else if(fraction!==undefined)$('progress').value=fraction;render();};
 try{await installFromFolder(selection,report,phase=>gameCall(game=>game.milestone(phase)));}
 catch(e){gameCall(game=>game.failed());report('Installationen avbröts. Välj spelmappen igen för att försöka på nytt. '+String(e.message).slice(0,300),'Installation interrupted. Choose the game folder again to retry. '+String(e.message).slice(0,300));}
 finally{clearInterval(clock);$('folder').disabled=false;$('folder').value='';render();}
};
const audio=$('audio');let context,analyser,frequencies,manualPause=false;
function updateAudio(){$('music').textContent=text()[audio.paused?'play':'pause'];$('music').setAttribute('aria-pressed',String(!audio.paused));}
async function play(){
  if(!context){context=new AudioContext();analyser=context.createAnalyser();analyser.fftSize=256;context.createMediaElementSource(audio).connect(analyser);analyser.connect(context.destination);frequencies=new Uint8Array(analyser.frequencyBinCount);}
  await context.resume();await audio.play();updateAudio();
}
$('music').onclick=async()=>{if(!audio.paused){manualPause=true;audio.pause();updateAudio();}else{manualPause=false;try{await play();}catch{$('music').textContent=text().audio_error;}}};
audio.addEventListener('pause',updateAudio);audio.addEventListener('play',updateAudio);
function fallback(e){if(e.target.closest?.('#music'))return;document.removeEventListener('pointerdown',fallback);document.removeEventListener('keydown',fallback);if(!manualPause)play().catch(()=>{});}
audio.play().then(()=>{audio.pause();play().catch(()=>{});}).catch(()=>{document.addEventListener('pointerdown',fallback);document.addEventListener('keydown',fallback);});
const embers=$('embers'),ctx=embers.getContext('2d'),fft=$('fft').getContext('2d');
let w,h,last=0;const particles=Array.from({length:65},()=>({x:Math.random(),y:Math.random(),speed:.008+Math.random()*.018,size:.6+Math.random()*1.3,phase:Math.random()*7}));
function resize(){w=embers.width=innerWidth;h=embers.height=innerHeight;}addEventListener('resize',resize);resize();
const reduced=matchMedia('(prefers-reduced-motion: reduce)');
let ambienceFrame=0;
function frame(t){ambienceFrame=0;if(document.hidden||siege?.opened)return;if(t-last<1000/24){ambienceFrame=requestAnimationFrame(frame);return;}const dt=Math.min(.05,(t-last)/1000);last=t;ctx.clearRect(0,0,w,h);
  if(!reduced.matches){for(const p of particles){p.y-=dt*p.speed;if(p.y<0)p.y=1;ctx.globalAlpha=.25+.45*Math.sin(p.y*Math.PI);ctx.fillStyle='#efa455';ctx.beginPath();ctx.arc(p.x*w+Math.sin(t*.0003+p.phase)*25,p.y*h,p.size,0,Math.PI*2);ctx.fill();}}
  fft.clearRect(0,0,130,32);if(analyser){analyser.getByteFrequencyData(frequencies);for(let i=0;i<24;i++){fft.fillStyle=i<12?'#8ebcaa':'#dfb174';const size=frequencies[i*3]/255*30;fft.fillRect(i*5,32-size,3,size);}}
  ambienceFrame=requestAnimationFrame(frame);
}
function syncAmbience(){cancelAnimationFrame(ambienceFrame);ambienceFrame=0;if(!document.hidden&&!siege?.opened)ambienceFrame=requestAnimationFrame(frame);else ctx.clearRect(0,0,w,h);}
addEventListener('siege-visibility',syncAmbience);document.addEventListener('visibilitychange',syncAmbience);render();syncAmbience();
