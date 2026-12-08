/* Blade & Mana: The Siege — original procedural Canvas artwork and game code.
   No game media, network traffic, build workers or installation controls. */
'use strict';
const Siege = (() => {
 const W=960,H=540,MAX_ENEMIES=14,MAX_PARTICLES=96;
 const clamp=(n,a,b)=>Math.max(a,Math.min(b,n));
 function project(lane,z){return {x:480+lane*Math.min(1,z/2)*290/(z+.7),y:505-195*z/(z+1.4),h:270/(z+.7)};}
 class Model {
  constructor(random=Math.random){this.random=random;this.milestones=new Set();this.reset();}
  reset(){
   this.enemies=[];this.particles=[];this.shots=[];this.wave=1;this.score=0;this.kills=0;this.combo=0;
   this.hp=this.milestones.has('prepared')?125:100;this.maxHp=this.hp;this.time=0;this.spawnIn=.5;this.spawned=0;
   this.waveKills=0;this.mode=0;this.charge=0;this.charging=false;this.kickCd=0;this.kickFlash=0;
   this.magicCd=0;this.damageFlash=0;this.shotFlash=0;this.dead=false;this.aim={x:480,y:260};this.makeProps();
  }
  makeProps(){this.props=[{kind:'barrel',lane:-1.4,z:2.5,hp:1},{kind:'barrel',lane:1.4,z:2.7,hp:1},{kind:'chandelier',x:265,y:90,hp:1,fall:0},{kind:'chandelier',x:695,y:90,hp:1,fall:0}];}
  beginBuild(){this.milestones.clear();this.mode=0;this.maxHp=100;this.hp=Math.min(this.hp,100);}
  complete(phase){
   if(this.milestones.has(phase))return false;
   this.milestones.add(phase);
   if(phase==='prepared'){this.maxHp=125;this.hp=Math.min(125,this.hp+25);}
   return true;
  }
  unlocked(mode){return mode===0||this.milestones.has(['','translated','compiled','linked'][mode]);}
  select(mode){if(this.unlocked(mode))this.mode=mode;}
  burst(x,y,color,n=16){for(let i=0;i<n;i++){
   if(this.particles.length>=MAX_PARTICLES)this.particles.shift();
   this.particles.push({x,y,vx:(this.random()-.5)*170,vy:(this.random()-.6)*150,life:.35+this.random()*.55,color,size:1+this.random()*4});
  }}
  spawn(){
   const orc=this.random()>.57;this.enemies.push({lane:(this.random()-.5)*4.2,z:5+this.random()*4,kind:orc?'orc':'undead',
    hp:(orc?4:2)+Math.min(3,Math.floor(this.wave/4)),speed:.45+Math.min(.8,this.wave*.055)+(orc?.03:.13),freeze:0,burn:0,attack:0,hit:0,phase:this.random()*6});
  }
  hit(enemy,damage,head=false,visual=true){
   if(enemy.hp<=0)return;enemy.hp-=damage;enemy.hit=.16;
   const p=project(enemy.lane,enemy.z);if(visual)this.burst(p.x,p.y-p.h*(head?.83:.55),'#8f2930',10);
   if(enemy.hp<=0){
    this.kills++;this.waveKills++;this.combo=this.time-this.lastKill<3?Math.min(5,this.combo+1):1;this.lastKill=this.time;
    this.score+=(head?160:100)*this.combo;this.burst(p.x,p.y-p.h*.4,enemy.kind==='orc'?'#86ac63':'#b0c1a6',13);
   }
  }
  propRect(prop){
   if(prop.kind==='chandelier')return {x:prop.x-48,y:prop.y-20,w:96,h:48};
   const p=project(prop.lane,prop.z);return {x:p.x-23,y:p.y-60,w:46,h:60};
  }
  detonate(prop){
   prop.hp=0;const p=project(prop.lane,prop.z);this.burst(p.x,p.y-30,'#ffb45c',36);
   this.shots.push({x:p.x,y:p.y-30,life:.4,color:'#ffb45c',blast:true});
   for(const e of this.enemies)if(Math.hypot(e.lane-prop.lane,(e.z-prop.z)*.65)<2.2)this.hit(e,9);
  }
  fire(){
   if(this.dead||!this.charging)return false;
   const power=clamp(this.charge/1.1,.12,1),x=this.aim.x,y=this.aim.y;this.charging=false;this.charge=0;
   const colors=['#e9dfbc','#8edfff','#ff9b4e','#c5a6ff'];this.shots.push({x,y,life:.16,color:colors[this.mode]});this.shotFlash=.15;
   const candidates=[];
   for(const e of this.enemies){const p=project(e.lane,e.z);if(e.hp>0&&Math.abs(x-p.x)<p.h*.29&&y>p.y-p.h&&y<p.y)candidates.push({e,z:e.z,p});}
   for(const prop of this.props){if(!prop.hp)continue;const r=this.propRect(prop);if(x>=r.x&&x<=r.x+r.w&&y>=r.y&&y<=r.y+r.h)candidates.push({prop,z:prop.kind==='chandelier'?0:prop.z});}
   candidates.sort((a,b)=>a.z-b.z);
   for(const target of candidates){
    if(target.prop){if(target.prop.kind==='barrel')this.detonate(target.prop);else{target.prop.hp=0;target.prop.fall=.01;}break;}
    const {e,p}=target,head=y<p.y-p.h*.72;this.hit(e,(.6+power*3)*(head?1.8:1),head);
    if(this.mode===1)e.freeze=2+power*2;
    if(this.mode===2){e.burn=2.5;this.burst(p.x,y,'#ffb653',20);for(const other of this.enemies)if(other!==e&&Math.hypot(other.lane-e.lane,other.z-e.z)<1.1)this.hit(other,1.5*power);}
    if(this.mode!==3)break;
   }
   if(!candidates.length)this.burst(x,y,colors[this.mode],5);
   return true;
  }
  kick(){
   if(this.dead||this.kickCd>0)return false;this.kickCd=1.6;this.kickFlash=.3;
   for(const e of this.enemies)if(e.hp>0&&e.z<1.6){this.hit(e,3);e.z+=1.4;}
   return true;
  }
  tempest(){
   if(this.dead||this.magicCd>0||!this.milestones.has('shaders'))return false;
   this.magicCd=18;for(const e of this.enemies){this.hit(e,4);e.freeze=2;const p=project(e.lane,e.z);this.burst(p.x,p.y-p.h*.5,'#b7cfff',5);}return true;
  }
  tick(dt){
   if(this.dead)return;dt=clamp(dt,0,.05);this.time+=dt;
   this.kickCd=Math.max(0,this.kickCd-dt);this.magicCd=Math.max(0,this.magicCd-dt);
   this.kickFlash=Math.max(0,this.kickFlash-dt);this.damageFlash=Math.max(0,this.damageFlash-dt);this.shotFlash=Math.max(0,this.shotFlash-dt);
   if(this.charging)this.charge=Math.min(1.3,this.charge+dt);
   const quota=6+Math.min(18,this.wave*2);this.spawnIn-=dt;
   if(this.spawnIn<=0&&this.spawned<quota&&this.enemies.length<MAX_ENEMIES){this.spawn();this.spawned++;this.spawnIn=Math.max(.65,2.1-this.wave*.12);}
   for(const e of this.enemies){
    if(e.hp<=0)continue;e.freeze=Math.max(0,e.freeze-dt);e.hit=Math.max(0,e.hit-dt);
    if(e.burn>0){e.burn-=dt;this.hit(e,dt*.7,false,false);}
    if(e.hp<=0)continue;
    e.z=Math.max(.5,e.z-e.speed*dt*(e.freeze>0?.2:1));e.attack-=dt;
    if(e.z<.7&&e.attack<=0){this.hp=Math.max(0,this.hp-(e.kind==='orc'?17:11));e.attack=1.3;this.damageFlash=.35;if(!this.hp){this.dead=true;this.charging=false;}}
   }
   for(const prop of this.props)if(prop.kind==='chandelier'&&prop.fall>0){
    const before=prop.fall;prop.fall+=dt;
    if(before<.65&&prop.fall>=.65){this.burst(prop.x,400,'#e8c488',32);for(const e of this.enemies){const p=project(e.lane,e.z);if(e.z<5&&Math.abs(p.x-prop.x)<180)this.hit(e,20);}}
   }
   this.enemies=this.enemies.filter(e=>e.hp>0);
   if(this.spawned===quota&&!this.enemies.length){this.wave++;this.spawned=0;this.waveKills=0;this.spawnIn=1.5;this.hp=Math.min(this.maxHp,this.hp+12);this.makeProps();}
   for(const p of this.particles){p.life-=dt;p.x+=p.vx*dt;p.y+=p.vy*dt;p.vy+=130*dt;}
   this.particles=this.particles.filter(p=>p.life>0);for(const s of this.shots)s.life-=dt;this.shots=this.shots.filter(s=>s.life>0).slice(-12);
  }
 }
 function surface(w,h){const c=document.createElement('canvas');c.width=w;c.height=h;return c;}
 function glow(radius,color){const c=surface(radius*2,radius*2),g=c.getContext('2d'),v=g.createRadialGradient(radius,radius,1,radius,radius,radius);v.addColorStop(0,color);v.addColorStop(1,'#0000');g.fillStyle=v;g.fillRect(0,0,radius*2,radius*2);return c;}
 function monster(kind){
  const c=surface(128,192),g=c.getContext('2d'),orc=kind==='orc';
  // Hand-drawn silhouettes, armour, cloth, tusks and lit eyes; cached once.
  g.fillStyle='#111619';g.beginPath();g.ellipse(64,184,47,7,0,0,Math.PI*2);g.fill();
  g.fillStyle=orc?'#29312b':'#34313b';g.beginPath();g.moveTo(40,115);g.lineTo(32,182);g.lineTo(53,182);g.lineTo(64,137);g.lineTo(76,182);g.lineTo(98,182);g.lineTo(86,112);g.fill();
  g.fillStyle=orc?'#5c7350':'#707e73';
  g.beginPath();g.moveTo(37,54);g.lineTo(18,73);g.lineTo(8,133);g.lineTo(24,142);g.lineTo(35,91);g.lineTo(43,87);g.lineTo(91,86);g.lineTo(106,145);g.lineTo(121,132);g.lineTo(111,70);g.lineTo(89,52);g.closePath();g.fill();
  const body=g.createLinearGradient(36,55,94,121);body.addColorStop(0,orc?'#687264':'#777178');body.addColorStop(.5,'#282f34');body.addColorStop(1,'#11191c');g.fillStyle=body;
  g.beginPath();g.moveTo(36,57);g.lineTo(94,57);g.lineTo(89,124);g.lineTo(64,139);g.lineTo(38,121);g.fill();
  g.strokeStyle='#9c8a68';g.lineWidth=4;g.beginPath();g.moveTo(37,65);g.lineTo(90,113);g.moveTo(89,64);g.lineTo(43,115);g.stroke();
  g.fillStyle=orc?'#738c59':'#a2ac94';g.beginPath();g.ellipse(65,35,orc?25:20,29,0,0,Math.PI*2);g.fill();
  g.fillStyle=orc?'#43593b':'#677269';g.beginPath();g.moveTo(65,8);g.lineTo(86,27);g.lineTo(81,57);g.lineTo(63,64);g.lineTo(67,40);g.fill();
  g.fillStyle='#121519';g.fillRect(45,28,15,8);g.fillRect(70,28,14,8);g.fillRect(53,49,26,6);
  g.fillStyle=orc?'#ffc664':'#8de7cf';g.fillRect(49,30,7,3);g.fillRect(73,30,7,3);
  g.fillStyle='#d2c8a3';g.beginPath();g.moveTo(49,53);g.lineTo(47,40);g.lineTo(57,52);g.moveTo(74,54);g.lineTo(83,40);g.lineTo(82,53);g.fill();
  g.fillStyle='#434b50';g.beginPath();g.moveTo(18,68);g.lineTo(30,46);g.lineTo(45,62);g.lineTo(36,81);g.fill();
  if(orc){g.strokeStyle='#524a35';g.lineWidth=9;g.beginPath();g.moveTo(111,146);g.lineTo(110,69);g.stroke();g.fillStyle='#9b9b8c';g.beginPath();g.moveTo(109,62);g.lineTo(125,75);g.lineTo(126,96);g.lineTo(105,86);g.fill();}
  else{g.strokeStyle='#b8b6a1';g.lineWidth=4;for(let i=0;i<4;i++){g.beginPath();g.moveTo(107+i*3,126);g.lineTo(110+i*3,148);g.stroke();}}
  return c;
 }
 function cathedral(){
  const c=surface(W,H),g=c.getContext('2d');g.fillStyle='#080e13';g.fillRect(0,0,W,H);
  const light=g.createRadialGradient(480,195,5,480,210,520);light.addColorStop(0,'#27443d');light.addColorStop(.4,'#152725');light.addColorStop(1,'#04080d');g.fillStyle=light;g.fillRect(0,0,W,H);
  // Rib vaults and receding stone pillars.
  for(let i=0;i<6;i++){
   const d=i/6,left=35+d*325,right=W-left,top=5+d*105,bottom=H-d*370;
   g.strokeStyle=i%2?'#34403d':'#283735';g.lineWidth=24-i*3;
   g.beginPath();g.moveTo(left,bottom);g.lineTo(left,top+125);g.quadraticCurveTo(left+10,top+40,480,top-75);g.quadraticCurveTo(right-10,top+40,right,top+125);g.lineTo(right,bottom);g.stroke();
   g.strokeStyle='#6b6b5544';g.lineWidth=2;g.beginPath();g.moveTo(left+11,bottom);g.lineTo(left+11,top+125);g.quadraticCurveTo(left+24,top+35,480,top-60);g.stroke();
   for(let y=top+130;y<bottom;y+=35){g.fillStyle='#070c1099';g.fillRect(left-12,y,25,3);g.fillRect(right-12,y,25,3);}
  }
  g.fillStyle='#101b1c';g.beginPath();g.moveTo(330,170);g.lineTo(630,170);g.lineTo(W,H);g.lineTo(0,H);g.fill();
  g.strokeStyle='#46504a55';g.lineWidth=1;
  for(let i=-6;i<=6;i++){g.beginPath();g.moveTo(480+i*16,170);g.lineTo(480+i*170,H);g.stroke();}
  for(let i=1;i<13;i++){const y=170+Math.pow(i/12,2)*370;g.beginPath();g.moveTo(0,y);g.lineTo(W,y);g.stroke();}
  g.fillStyle='#0a1116';g.beginPath();g.moveTo(425,190);g.lineTo(425,100);g.quadraticCurveTo(425,64,480,36);g.quadraticCurveTo(535,64,535,100);g.lineTo(535,190);g.fill();
  g.strokeStyle='#667b6544';g.lineWidth=4;g.stroke();
  for(let i=0;i<9;i++){g.strokeStyle=i%2?'#8a80614a':'#5f9a8944';g.beginPath();g.moveTo(430+i*12,170);g.lineTo(480,50);g.stroke();}
  // Fallen masonry and altar steps.
  for(const [x,y,w,h] of [[360,178,240,8],[340,186,280,8],[75,440,64,23],[815,425,49,31],[135,350,28,21],[747,337,36,19]]){g.fillStyle='#39403a';g.fillRect(x,y,w,h);g.fillStyle='#192522';g.fillRect(x+4,y+h*.4,w-8,h*.6);}
  const vignette=g.createRadialGradient(480,270,120,480,270,600);vignette.addColorStop(0,'#0000');vignette.addColorStop(1,'#010309cc');g.fillStyle=vignette;g.fillRect(0,0,W,H);return c;
 }
 class View {
  constructor(dialog,onVisibility=()=>{}){
   this.dialog=dialog;this.canvas=dialog.querySelector('canvas');this.ctx=this.canvas.getContext('2d',{alpha:false});
   this.model=new Model();this.scene=cathedral();this.lights={170:glow(170,'#ec9c463c'),75:glow(75,'#ec9c463c')};this.portalLights=[glow(110,'#b896f866'),glow(164,'#9cfbe999')];this.sprites={undead:monster('undead'),orc:monster('orc')};
   this.lang='en';this.opened=false;this.paused=false;this.raf=0;this.last=0;this.lastHud=0;this.keys=new Set();this.onVisibility=onVisibility;
   this.metrics={frames:0,ema:0,max:0};this.toast='';this.toastUntil=0;this.buildState='idle';this.buildMessage=['',''];
   this.reduced=matchMedia('(prefers-reduced-motion: reduce)');this.fps=24;
   this.canvas.width=W;this.canvas.height=H;
   this.bind();this.localize();
   // Decode once, then use small cached surfaces. Missing art keeps the procedural fallback.
   const backdrop=new Image();backdrop.onload=()=>{const c=surface(W,H),g=c.getContext('2d');g.drawImage(backdrop,0,0,W,H);g.fillStyle='#06101733';g.fillRect(0,0,W,H);this.scene=c;this.painted=true;};backdrop.src='/build/siege-cathedral.png';
   const atlas=new Image();atlas.onload=()=>{for(const [i,name] of ['undead','orc'].entries()){const c=surface(128,192),g=c.getContext('2d');g.drawImage(atlas,i*atlas.width/2,0,atlas.width/2,atlas.height,0,0,128,192);this.sprites[name]=c;}};atlas.src='/build/siege-enemies.png';
  }
  t(en,sv){return this.lang==='sv'?sv:en;}
  bind(){
   const c=this.canvas;
   const aim=e=>{const r=c.getBoundingClientRect();this.model.aim={x:clamp((e.clientX-r.left)*W/r.width,0,W),y:clamp((e.clientY-r.top)*H/r.height,0,H)};};
   c.addEventListener('pointermove',aim);
   c.addEventListener('pointerdown',e=>{if(e.button!==0||this.paused||this.model.dead)return;e.preventDefault();aim(e);c.focus();this.pointer=e.pointerId;c.setPointerCapture(e.pointerId);this.model.charging=true;this.model.charge=0;});
   c.addEventListener('pointerup',e=>{if(e.pointerId!==this.pointer)return;aim(e);if(!this.paused)this.model.fire();this.pointer=null;});
   c.addEventListener('pointercancel',()=>this.cancelCharge());c.addEventListener('lostpointercapture',()=>this.cancelCharge());
   c.addEventListener('contextmenu',e=>{e.preventDefault();if(!this.paused)this.model.kick();});
   c.addEventListener('keydown',e=>{
    const key=e.key.toLowerCase();if([' ','f','q','p','1','2','3','4','arrowleft','arrowright','arrowup','arrowdown','w','a','s','d','enter'].includes(key))e.preventDefault();
    if(key==='p'&&!e.repeat){this.pause(!this.paused);return;}
    if(this.paused||this.model.dead)return;
    if(key===' ')this.model.kick();if(key==='q')this.model.tempest();if(/^[1-4]$/.test(key))this.model.select(+key-1);
    if((key==='f'||key==='enter')&&!e.repeat){this.model.charging=true;this.model.charge=0;}
    this.keys.add(key);
   });
   c.addEventListener('keyup',e=>{const key=e.key.toLowerCase();this.keys.delete(key);if((key==='f'||key==='enter')&&!this.paused)this.model.fire();});
   c.addEventListener('blur',()=>this.cancelCharge());
   document.addEventListener('visibilitychange',()=>{if(document.hidden&&this.opened)this.pause(true);});
   window.addEventListener('blur',()=>{if(this.opened)this.pause(true);});
   this.dialog.addEventListener('close',()=>this.close());
   this.dialog.querySelector('[data-siege="close"]').onclick=()=>this.close();
   this.dialog.querySelector('[data-siege="pause"]').onclick=()=>{this.pause(!this.paused);c.focus();};
   this.dialog.querySelector('[data-siege="restart"]').onclick=()=>{this.model.reset();this.pause(false);c.focus();};
   this.dialog.querySelector('[data-siege="kick"]').onclick=()=>{if(!this.paused)this.model.kick();c.focus();};
   this.dialog.querySelector('[data-siege="magic"]').onclick=()=>{if(!this.paused)this.model.tempest();c.focus();};
   for(const b of this.dialog.querySelectorAll('[data-arrow]'))b.onclick=()=>{this.model.select(+b.dataset.arrow);c.focus();};
  }
  cancelCharge(){this.model.charging=false;this.model.charge=0;this.keys.clear();this.pointer=null;}
  open(){if(this.opened)return;this.dialog.showModal();this.opened=true;this.paused=false;this.last=performance.now();this.localize();this.canvas.focus();this.onVisibility();this.schedule();}
  close(){if(!this.opened)return;this.opened=false;this.cancelCharge();cancelAnimationFrame(this.raf);this.raf=0;if(this.dialog.open)this.dialog.close();this.onVisibility();}
  pause(value){this.paused=value;this.cancelCharge();cancelAnimationFrame(this.raf);this.raf=0;this.last=performance.now();this.localize();if(this.opened){this.draw();if(!value)this.schedule();}}
  schedule(){if(!this.raf&&this.opened&&!this.paused&&!document.hidden&&!this.model.dead)this.raf=requestAnimationFrame(t=>this.frame(t));}
  frame(t){
   this.raf=0;if(!this.opened||this.paused||document.hidden)return;
   const interval=1000/this.fps;if(t-this.last>=interval){
    const dt=Math.min(.05,(t-this.last)/1000);this.last=t;const started=performance.now();
    const m=this.model,speed=310*dt;
    if(this.keys.has('a')||this.keys.has('arrowleft'))m.aim.x-=speed;if(this.keys.has('d')||this.keys.has('arrowright'))m.aim.x+=speed;
    if(this.keys.has('w')||this.keys.has('arrowup'))m.aim.y-=speed;if(this.keys.has('s')||this.keys.has('arrowdown'))m.aim.y+=speed;
    m.aim.x=clamp(m.aim.x,10,W-10);m.aim.y=clamp(m.aim.y,10,H-10);m.tick(dt);this.draw();
    const cost=performance.now()-started;this.metrics.frames++;this.metrics.ema=this.metrics.ema*.95+cost*.05;this.metrics.max=Math.max(this.metrics.max,cost);
    if(this.metrics.ema>7)this.fps=15;
    if(t-this.lastHud>200||m.dead){this.hud();this.lastHud=t;}
   }
   this.schedule();
  }
  setLanguage(lang){this.lang=lang;this.localize();if(this.opened)this.draw();}
  beginBuild(){this.model.beginBuild();this.buildState='building';this.buildMessage=['',''];this.toast='';this.hud();}
  milestone(phase){
   if(this.model.complete(phase)){
    const names={prepared:['WARD AWAKENED · +25 vitality','SKÖLDEN VAKNAR · +25 liv'],translated:['FROST ARROWS · 2','ISPILAR · 2'],compiled:['FIRE ARROWS · 3','ELDPILAR · 3'],linked:['ARCANE PIERCING · 4','MAGISK GENOMSLAGSKRAFT · 4'],shaders:['TEMPEST UNLOCKED · Q','STORMEN ÄR DIN · Q'],sent:['SENT TO PS4. THE PORTAL IS OPEN.','SKICKAT TILL PS4. PORTALEN ÄR ÖPPEN.']};
    this.toast=phase;this.toastUntil=this.model.time+5;
    if(phase==='sent')this.buildState='sent';this.upgradeNames=names;this.hud();if(this.opened&&!this.raf)this.draw();
   }
  }
  progress(sv,en){this.buildMessage=[sv,en];this.hud();}
  failed(){this.buildState='error';this.hud();}
  localize(){
   const labels={close:['Back to installer','Till installeraren'],pause:[this.paused?'Resume':'Pause',this.paused?'Fortsätt':'Pausa'],restart:['New siege','Ny belägring'],kick:['Kick · Space / right-click','Sparka · Mellanslag / högerklick'],magic:['Tempest · Q','Storm · Q']};
   for(const [id,pair] of Object.entries(labels))this.dialog.querySelector('[data-siege="'+id+'"]').textContent=this.t(...pair);
   this.dialog.querySelector('.siege-instructions').textContent=this.t('Hold to draw. Release to fire. Aim for the head. Shoot barrels and chandeliers. Keyboard: WASD / arrows to aim, hold F to draw, Space to kick, P to pause. Esc returns to the installer.','Håll inne för att spänna. Släpp för att skjuta. Sikta mot huvudet. Skjut tunnor och ljuskronor. Tangentbord: WASD / pilar siktar, håll F för bågen, Mellanslag sparkar, P pausar. Esc återgår till installeraren.');
   ['Wood','Frost','Fire','Arcane'].forEach((name,i)=>{this.dialog.querySelector('[data-arrow="'+i+'"]').textContent=(i+1)+' · '+this.t(name,['Trä','Is','Eld','Magi'][i]);});
   this.hud();
  }
  hud(){
   const m=this.model;
   this.dialog.querySelector('.siege-score').textContent=this.t('WAVE ','VÅG ')+m.wave+' · '+this.t('SCORE ','POÄNG ')+m.score+' · '+this.t('VITALITY ','LIV ')+Math.ceil(m.hp)+' / '+m.maxHp;
   for(const b of this.dialog.querySelectorAll('[data-arrow]')){b.disabled=!m.unlocked(+b.dataset.arrow);b.setAttribute('aria-pressed',String(m.mode===+b.dataset.arrow));}
   this.dialog.querySelector('[data-siege="magic"]').disabled=!m.milestones.has('shaders')||m.magicCd>0;
   this.dialog.querySelector('[data-siege="kick"]').disabled=m.kickCd>0;
   const build=this.dialog.querySelector('.siege-build');
   const message=this.buildState==='idle'?this.t('PRACTICE · Start a build to awaken magic. Your score never affects installation.','ÖVNING · Starta ett bygge för att väcka magin. Poängen påverkar aldrig installationen.'):
    this.buildState==='sent'?this.t('Sent to PS4. The portal is open. Install the game PKG using Package Installer.','Skickat till PS4. Portalen är öppen. Installera spelpaketet via Package Installer.'):
    this.buildState==='error'?this.t('The build stopped. Return to the installer to retry; playing does not restart it.','Bygget avbröts. Återgå till installeraren för att försöka igen; spelet startar inte om bygget.'):
    this.buildMessage[this.lang==='sv'?0:1]||this.t('The forge is working. Transfer to PS4 will happen automatically.','Smedjan arbetar. Överföringen till PS4 sker automatiskt.');
   if(build.textContent!==message)build.textContent=message;
  }
  draw(){
   const g=this.ctx,m=this.model,t=m.time,soft=this.reduced.matches;
   const ox=soft?0:(m.aim.x-480)*-.009;
   g.fillStyle='#070e12';g.fillRect(0,0,W,H);g.drawImage(this.scene,Math.round(ox),0);
   // Portal light begins after verified linking, fully opens only after transfer.
   if(m.milestones.has('linked')){
    const complete=m.milestones.has('sent'),r=complete?82:55,pulse=soft?1:1+Math.sin(t*1.8)*.04;
    g.drawImage(this.portalLights[complete?1:0],480-r*2,265-r*2);
    g.strokeStyle=complete?'#8ee8d7':'#9d8bc8';g.lineWidth=3;g.beginPath();g.ellipse(480,260,r*.62*pulse,r*pulse,0,0,Math.PI*2);g.stroke();
    g.fillStyle=complete?'#6acdb522':'#583e7b33';g.fill();
    for(let i=0;i<12;i++){const a=i*Math.PI/6+(soft?0:t*.18);g.fillStyle='#e7d6a5';g.fillRect(480+Math.cos(a)*r*.69-2,260+Math.sin(a)*r*1.08-2,4,4);}
   }
   // Four cheap radial light pools; static when reduced motion is requested.
   for(const [x,y,r] of (this.painted?[[112,215,170],[850,215,170],[250,265,75],[710,265,75]]:[[140,190,170],[820,190,170],[315,161,75],[645,161,75]])){
    const f=soft?1:.88+Math.sin(t*9+x)*.06+Math.sin(t*17)*.04;
    g.globalAlpha=f;g.drawImage(this.lights[r],x-r,y-r);g.globalAlpha=1;if(this.painted)continue;
    g.fillStyle='#57422d';g.fillRect(x-4,y+2,8,27);g.fillStyle='#efaa4e';g.beginPath();g.moveTo(x-7,y+6);g.quadraticCurveTo(x-8,y-7,x+2,y-22*f);g.quadraticCurveTo(x+10,y-4,x+7,y+6);g.fill();g.fillStyle='#ffe7a4';g.fillRect(x-2,y-8,4,12);
   }
   const entities=[...m.enemies.map(e=>({e,z:e.z})),...m.props.filter(p=>p.kind==='barrel'&&p.hp).map(p=>({p,z:p.z}))].sort((a,b)=>b.z-a.z);
   for(const item of entities){
    if(item.e){const e=item.e,p=project(e.lane,e.z),bob=soft?0:Math.sin(t*5+e.phase)*p.h*.018;
     g.fillStyle='#0009';g.beginPath();g.ellipse(p.x,p.y,p.h*.35,p.h*.07,0,0,Math.PI*2);g.fill();
     g.globalAlpha=clamp(1.2-e.z*.07,.3,1);g.drawImage(this.sprites[e.kind],p.x-p.h/3,p.y-p.h+bob,p.h*2/3,p.h);g.globalAlpha=1;
     if(e.freeze>0){g.fillStyle='#7ed6fa44';g.fillRect(p.x-p.h*.23,p.y-p.h*.9,p.h*.46,p.h*.88);}
     if(e.burn>0){g.fillStyle='#fa9f4888';for(let i=0;i<3;i++){g.beginPath();g.moveTo(p.x+(i-1)*p.h*.16,p.y-p.h*.3);g.lineTo(p.x+(i-1)*p.h*.16-5,p.y-p.h*(.5+.13*Math.sin(t*10+i)));g.lineTo(p.x+(i-1)*p.h*.16+6,p.y-p.h*.3);g.fill();}}
     if(e.hit>0&&!soft){g.strokeStyle='#f6d5aa99';g.strokeRect(p.x-p.h*.22,p.y-p.h*.94,p.h*.44,p.h*.9);}
    }else{
     const r=m.propRect(item.p);g.fillStyle='#523622';g.fillRect(r.x,r.y,r.w,r.h);g.strokeStyle='#a89061';g.lineWidth=3;g.strokeRect(r.x,r.y+4,r.w,r.h-8);g.fillStyle='#242d2b';g.fillRect(r.x,r.y+13,r.w,6);g.fillRect(r.x,r.y+43,r.w,6);g.fillStyle='#d8934c';g.beginPath();g.moveTo(r.x+23,r.y+18);g.lineTo(r.x+13,r.y+36);g.lineTo(r.x+31,r.y+36);g.closePath();g.fill();
    }
   }
   for(const p of m.props.filter(p=>p.kind==='chandelier')){
    if(p.fall>.8)continue;const y=p.y+p.fall*p.fall*600;
    g.strokeStyle='#7a745d';g.lineWidth=2;g.beginPath();g.moveTo(p.x,0);g.lineTo(p.x,y-8);g.stroke();g.strokeStyle='#aa8a52';g.lineWidth=5;g.beginPath();g.ellipse(p.x,y,43,12,0,0,Math.PI*2);g.stroke();
    for(let i=-2;i<=2;i++){g.fillStyle='#c8b991';g.fillRect(p.x+i*17-2,y-16,4,17);g.fillStyle='#ffcb6e';g.fillRect(p.x+i*17-2,y-22,4,7);}
   }
   // Mist consists of four translucent ellipses, no full-frame pixel filters.
   if(!soft){g.fillStyle='#b8d5c00a';for(let i=0;i<4;i++){g.beginPath();g.ellipse(120+i*240+Math.sin(t*.15+i)*65,360+i%2*65,260,20,0,0,Math.PI*2);g.fill();}}
   for(const p of m.particles){g.globalAlpha=Math.min(1,p.life*2);g.fillStyle=p.color;g.fillRect(p.x,p.y,p.size,p.size);}g.globalAlpha=1;
   for(const s of m.shots){g.strokeStyle=s.color;g.lineWidth=s.blast?3:2;g.globalAlpha=clamp(s.life*5,0,1);g.beginPath();if(s.blast)g.arc(s.x,s.y,(.4-s.life)*260+10,0,Math.PI*2);else{g.moveTo(640,480);g.lineTo(s.x,s.y);}g.stroke();}g.globalAlpha=1;
   this.bow(g);
   if(m.kickFlash>0){const v=Math.sin(m.kickFlash/.3*Math.PI);g.save();g.translate(500,570-v*170);g.rotate(-.25);g.fillStyle='#30271f';g.fillRect(-28,-20,62,150);g.fillStyle='#6d5c44';g.fillRect(-33,-40,70,42);g.strokeStyle='#b8a378';g.lineWidth=5;g.strokeRect(-33,-40,70,42);g.restore();}
   if(m.damageFlash>0&&!soft){g.strokeStyle='#ad273a66';g.lineWidth=35;g.strokeRect(0,0,W,H);}
   const {x,y}=m.aim;g.strokeStyle=m.charging?'#f7d28f':'#ddd8bd';g.lineWidth=1;g.beginPath();g.moveTo(x-10,y);g.lineTo(x-3,y);g.moveTo(x+3,y);g.lineTo(x+10,y);g.moveTo(x,y-10);g.lineTo(x,y-3);g.moveTo(x,y+3);g.lineTo(x,y+10);g.stroke();
   if(m.charging){g.strokeStyle='#e2b975';g.lineWidth=3;g.beginPath();g.arc(x,y,17,-Math.PI/2,-Math.PI/2+clamp(m.charge/1.1,0,1)*Math.PI*2);g.stroke();}
   g.textAlign='center';g.font='13px Georgia';g.fillStyle='#f0ddb5';
   if(this.toast&&t<this.toastUntil&&this.upgradeNames)g.fillText(this.t(...this.upgradeNames[this.toast]),480,32);
   if(m.milestones.has('sent')){g.fillStyle='#071015bb';g.fillRect(190,44,580,53);g.fillStyle='#b8f5de';g.font='18px Georgia';g.fillText(this.t('Sent to PS4. The portal is open.','Skickat till PS4. Portalen är öppen.'),480,67);g.font='12px Georgia';g.fillText(this.t('Your weapon is forged. Your world awaits.','Ditt vapen är smitt. Din värld väntar.'),480,86);}
   if(this.paused||m.dead){g.fillStyle='#041013c9';g.fillRect(0,0,W,H);g.fillStyle='#f0ddb5';g.font='34px Georgia';g.fillText(this.paused?this.t('THE SIEGE WAITS','BELÄGRINGEN VÄNTAR'):this.t('YOU HELD THE LINE','DU HÖLL STÅND'),480,240);g.font='16px Georgia';g.fillText(this.t('The installer keeps working.','Installeraren fortsätter arbeta.'),480,275);g.fillText(this.paused?this.t('Resume when you are ready.','Fortsätt när du är redo.'):this.t('Start a new siege below.','Starta en ny belägring nedan.'),480,304);}
   g.textAlign='left';
  }
  bow(g){
   const m=this.model,c=clamp(m.charge/1.1,0,1),sway=this.reduced.matches?0:Math.sin(m.time*1.6)*3;
   g.save();g.translate(650+sway,410+c*5);g.rotate(-.08);
   const nx=85+c*85,ny=nx*.62,colors=['#e8d6a5','#9ce6ff','#ffae5d','#c8aeff'];
   // The grip is the origin. Both limbs, the wrapped fingers and arrow rest
   // share it; the nock stays on the string as the draw hand pulls back.
   g.lineCap='round';
   g.strokeStyle='#241d18';g.lineWidth=17;g.beginPath();g.moveTo(32+c*12,-185+c*12);
   g.bezierCurveTo(-28,-148,-14,-65,0,0);g.bezierCurveTo(-14,65,-28,133,32+c*12,170-c*12);g.stroke();
   g.strokeStyle='#aa8149';g.lineWidth=9;g.stroke();
   g.strokeStyle='#d5b77b';g.lineWidth=2;g.stroke();
   g.strokeStyle='#dbcfab';g.lineWidth=1.5;g.beginPath();g.moveTo(32+c*12,-185+c*12);g.lineTo(nx,ny);g.lineTo(32+c*12,170-c*12);g.stroke();
   g.strokeStyle='#352920';g.lineWidth=16;g.beginPath();g.moveTo(0,-5);g.lineTo(0,39);g.stroke();
   // Left forearm reaches the grip; cuff, palm and curled fingers overlap it.
   g.fillStyle='#372f28';g.beginPath();g.moveTo(-108,170);g.lineTo(-60,67);g.lineTo(-19,15);g.lineTo(14,32);g.lineTo(-11,94);g.lineTo(-37,170);g.closePath();g.fill();
   g.fillStyle='#67513a';g.beginPath();g.moveTo(-62,70);g.lineTo(-22,25);g.lineTo(14,43);g.lineTo(-12,96);g.closePath();g.fill();
   g.strokeStyle='#b29562';g.lineWidth=3;g.beginPath();g.moveTo(-57,75);g.lineTo(-15,94);g.stroke();
   g.fillStyle='#98734d';g.beginPath();g.ellipse(-12,25,17,25,-.35,0,Math.PI*2);g.fill();
   for(let i=0;i<4;i++){g.strokeStyle='#493525';g.lineWidth=10;g.beginPath();g.moveTo(-5,9+i*9);g.quadraticCurveTo(12,5+i*9,10,13+i*9);g.stroke();g.strokeStyle='#b48b5e';g.lineWidth=6;g.stroke();}
   g.strokeStyle='#c19a6c';g.lineWidth=9;g.beginPath();g.moveTo(-22,18);g.quadraticCurveTo(-21,-3,-5,1);g.lineTo(5,5);g.stroke();
   // Arrow lies across the rest, pointing into the scene instead of upright.
   g.strokeStyle='#3a2b1c';g.lineWidth=5;g.beginPath();g.moveTo(nx,ny);g.lineTo(-165,-102);g.stroke();
   g.strokeStyle=colors[m.mode];g.lineWidth=2;g.stroke();
   g.fillStyle=colors[m.mode];g.beginPath();g.moveTo(-182,-113);g.lineTo(-158,-107);g.lineTo(-168,-93);g.closePath();g.fill();
   g.fillStyle='#cebc93';g.beginPath();g.moveTo(nx-13,ny-8);g.lineTo(nx-35,ny-32);g.lineTo(nx-41,ny-27);g.lineTo(nx-27,ny-17);g.closePath();g.fill();
   // Right draw hand hooks the string immediately behind the nock.
   g.fillStyle='#40352b';g.beginPath();g.moveTo(nx+14,ny+5);g.lineTo(nx+70,ny+65);g.lineTo(nx+21,ny+94);g.lineTo(nx-9,ny+26);g.closePath();g.fill();
   g.fillStyle='#9e7851';g.beginPath();g.ellipse(nx+9,ny+15,18,23,-.6,0,Math.PI*2);g.fill();
   g.strokeStyle='#c09a6b';g.lineWidth=8;g.beginPath();g.moveTo(nx+13,ny+8);g.quadraticCurveTo(nx-9,ny-12,nx-5,ny+3);g.stroke();
   g.strokeStyle='#5e432d';g.lineWidth=2;g.beginPath();g.moveTo(nx+2,ny+17);g.lineTo(nx+18,ny+25);g.stroke();g.restore();
  }
 }
 return {Model,View,project,MAX_ENEMIES,MAX_PARTICLES};
})();
if(typeof module!=='undefined')module.exports=Siege;
