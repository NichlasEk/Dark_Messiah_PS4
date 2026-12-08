'use strict';
const assert=require('node:assert/strict');
const {Model,project,MAX_ENEMIES,MAX_PARTICLES}=require('../eutherport/browser/siege.js');
function enemy(z=3){return {lane:0,z,kind:'undead',hp:2,speed:.7,freeze:0,burn:0,attack:0,hit:0,phase:0};}
function shoot(m,x,y,power=1.1){m.aim={x,y};m.charging=true;m.charge=power;assert(m.fire());}
{
 const m=new Model(()=>.5),e=enemy(),p=project(e.lane,e.z);m.enemies=[e];shoot(m,p.x,p.y-p.h*.86);
 assert(e.hp<=0);assert.equal(m.kills,1);assert.equal(m.score,160);
}
{
 const m=new Model(()=>.5);m.select(3);assert.equal(m.mode,0);
 for(const phase of ['prepared','translated','compiled','linked','shaders'])assert(m.complete(phase));
 assert(!m.complete('prepared'));assert.equal(m.maxHp,125);assert.equal(m.hp,125);
 m.select(1);const e=enemy();e.hp=10;m.enemies=[e];let p=project(0,e.z);shoot(m,p.x,p.y-p.h*.5);assert(e.freeze>0);
 m.reset();assert(m.milestones.has('shaders'));assert.equal(m.maxHp,125);
 m.beginBuild();assert.equal(m.milestones.size,0);assert.equal(m.mode,0);
}
{
 const m=new Model(),near=enemy(.6),far=enemy(4);near.hp=8;m.enemies=[near,far];assert(m.kick());assert(near.z>1.6);assert.equal(far.hp,2);assert(!m.kick());
}
{
 const m=new Model(()=>.5),barrel=m.props[0],e=enemy(barrel.z+.5);e.lane=barrel.lane;m.enemies=[e];const r=m.propRect(barrel);
 shoot(m,r.x+5,r.y+25);assert.equal(barrel.hp,0);assert(e.hp<=0);
 const chandelier=m.props[2],r2=m.propRect(chandelier);shoot(m,r2.x+10,r2.y+15);assert(chandelier.fall>0);
}
{
 const m=new Model(()=>.5);for(let i=0;i<10000;i++){m.hp=1000;m.tick(.05);}assert(m.enemies.length<=MAX_ENEMIES);
 m.burst(0,0,'red',500);assert.equal(m.particles.length,MAX_PARTICLES);
 m.dead=true;const snapshot=JSON.stringify(m);m.tick(1);assert.equal(JSON.stringify(m),snapshot);
}
console.log('PASS Siege: charged headshots, phase unlocks, restart, kick, traps, bounds, death');
