import {color,random,mul} from './geometry.js'
import {kit,red,bone,alloy,iron,ink,teal,amber,cyan,gold,tar,white} from './metro-kit.js'

const timber=color('be7543'),leaf=color('639942'),soil=color('523924')
export function commons(m,f,type,seed){
  const {box,beam,pos,sign,text,lamp}=kit(m,f)
  const tint=[red,teal,gold][seed%3]
  const pair=[-1,1]
  if(type==='thicket'){
    for(let j=0;j<7;j++){
      const x=.59*Math.sin(2.4*j),z=.59*Math.cos(2.4*j)
      const h=.36+.79*random(j,seed)
      const c=mul(leaf,.46+.62*random(seed,j))
      for(let k=0;k<3;k++){
        const a=seed+k*1.047,u=Math.sin(a)*.46,v=Math.cos(a)*.46
        m.strip(pos(x-u,.13,z-v),pos(x-u*.64,h,z-v*.64),pos(x+u*.64,h,z+v*.64),pos(x+u,.13,z+v),c,64,-1,-1,1,1)
      }
      if(j%3===0)beam([x,.17,z],[x*.78,h+.16,z*.77],.055,soil,5,.019)
    }
  }else if(type==='cafe'){
    const edge=(j,r,y)=>pos(Math.sin(j*Math.PI/6)*r,y,Math.cos(j*Math.PI/6)*r)
    beam([0,.16,0],[0,3.13,0],.047,alloy,8)
    beam([0,.16,0],[0,.23,0],.31,tar,10)
    beam([0,.88,0],[0,.96,0],.63,bone,12)
    for(let j=0;j<12;j++){
      const col=j%3?tint:bone
      m.strip(edge(j,.04,3.09),edge(j,1.53,2.67),edge(j+1,1.53,2.67),edge(j+1,.04,3.09),col,0,0,0,1,1)
      m.strip(edge(j,1.53,2.67),edge(j,1.53,2.52),edge(j+1,1.53,2.52),edge(j+1,1.53,2.67),col,0,0,0,1,1)
      m.tube(edge(j,0,2.88),edge(j,1.51,2.64),.014,.014,alloy,4)
    }
    for(const k of pair){
      box(k, .64,0,.48,.064,.5,tint)
      box(k*1.21,.9,0,.057,.48,.5,tint)
      for(const t of pair)box(k,.4,.209*t,.42,.48,.045,tar)
      beam([k*.39,.96,.06],[k*.39,1.1,.06],.054,bone,8,.069)
      beam([k*.39,1.1,.06],[k*.39,1.11,.06],.054,soil,8)
    }
  }else if(type==='pergola'){
    for(const k of pair){
      for(const t of pair){
        box(1.43*k,1.51,1.02*t,.14,2.7,.14,timber)
        box(1.43*k,.35,1.02*t,.21,.38,.21,iron)
        beam([1.43*k,2.14,1.02*t],[.82*k,2.8,1.02*t],.072,timber)
      }
      box(0,2.76,k*1.02,3.41,.19,.15,timber)
      box(0,.65,k*.76,2.1,.09,.37,timber)
      for(const j of pair)box(j*.76,.41,k*.76,.12,.5,.3,tar)
    }
    for(let i=-6;i<=6;i++){
      box(i*.254,2.95,0,.126,.17,2.55,timber)
      for(let j=0;j<3;j++){
        const z=random(seed+i,j)*2.4-1.2
        beam([i*.254,2.9,z],[i*.254+.22,3.08,z+.03],.21,mul(leaf,.51+random(i,j)),5,.14)
      }
    }
    for(const k of pair)box(k*.72,.58,0,.19,.84,.57,iron)
    for(let j=-2;j<=2;j++)box(0,.98,j*.178,2.16,.1,.16,timber)
    box(0,2.64,0,1.35,.062,.15,amber,11)
    lamp(0,2.51,0,amber,3)
  }else if(type==='allotment'){
    box(0,.41,0,2.1,.49,1.23,soil)
    for(const k of pair){
      for(let j=0;j<3;j++){
        box(0,.25+j*.18,k*.63,2.25,.164,.067,timber)
        box(k*1.07,.25+j*.18,0,.067,.164,1.26,timber)
      }
      for(const t of pair)box(k*1.07,.46,t*.65,.102,.61,.102,alloy)
    }
    for(let i=-3;i<=3;i++)for(let j=-1;j<=1;j++){
      const x=i*.29,z=j*.36,h=.91+.32*random(seed+i,j)
      for(const k of pair)beam([x,.62,z],[x+k*.113,h,z],.058,mul(leaf,.7+random(seed,i)),5,.123)
      if(i%2)beam([x,h,z],[x,h+.086,z],.071,tint)
    }
  }else if(type==='bikes'){
    for(const z of [-.51,0,.51]){
      for(const k of pair)beam([k*.37,.16,z],[k*.37,.99,z],.037,alloy)
      beam([-.37,.99,z],[.37,.99,z],.037,alloy)
      if(z===0)continue
      const line=(x,y,u,v,c,r=.026)=>beam([x,y,z+.1],[u,v,z+.1],r,c)
      for(const k of pair){
        const x=.56*k
        for(let i=0;i<12;i++){
          const a=i*Math.PI/6,b=a+Math.PI/6
          line(x+Math.sin(a)*.33,.49+Math.cos(a)*.33,x+Math.sin(b)*.33,.49+Math.cos(b)*.33,ink,.034)
          if(i%2)line(x,.49,x+Math.sin(a)*.33,.49+Math.cos(a)*.33,alloy,.012)
        }
        line(x,.49,0,.59,tint)
        line(x,.49,k*.32,1.16,tint)
        box(k*.32,1.17,z+.1,.16,.059,.21,tar)
      }
      line(0,.59,-.32,1.16,tint)
      line(-.31,1,.32,1,tint)
    }
  }else if(type==='directory'){
    box(0,.27,0,1.16,.22,.61,alloy)
    box(0,1.69,0,1.09,2.76,.38,tar)
    for(const k of pair){
      sign(0,1.63,k*.2,.98,1.55,seed%8,.81)
      text(0,2.75,k*.205,k*.92,.25,32+seed%16,white)
      box(k*.54,1.85,0,.052,2.42,.41,cyan,11)
    }
    lamp(0,2,.32,cyan,2.2)
  }else if(type==='skip'){
    box(0,.75,0,2.57,1.16,1.45,tint,3)
    for(const k of pair){
      box(0,1.32,k*.74,2.7,.099,.091,tar)
      box(k*1.29,1.32,0,.13,.099,1.48,tar)
      for(let j=-3;j<=3;j++)box(.39*j,.78,k*.73,.081,1.09,.09,mul(tint,.77))
      box(0,.92,k*.78,.68,.29,.025,ink)
      for(let j=-1;j<=1;j++)box(j*.18,.92,k*.799,.081,.29,.025,gold,0,.64)
    }
    for(let j=0;j<18;j++)box((random(seed,j)-.5)*1.89,1.34+random(seed+1,j)*.18,(random(j,seed)-.5)*.91,.61,.23,.34,[timber,alloy,iron][j%3],0,random(seed,j)-.5)
  }else if(type==='conduit'){
    for(const k of pair){
      box(k*1.08,.29,0,.36,.26,1.33,alloy)
      box(k*1.08,1,0,.13,1.54,.15,tar)
      box(k*1.08,1.8,0,.21,.15,.23,amber,11)
    }
    for(let i=0;i<3;i++){
      const y=.62+i*.44
      beam([-1.2,y,.21],[1.2,y,.21],.16,i===1?gold:iron,9)
      for(const k of pair)beam([k*.89,y,.21],[k*1.01,y,.21],.194,alloy,9)
    }
    box(0,1.03,.4,.52,.39,.083,ink)
    text(0,1.03,.45,.48,.18,42,bone)
  }else return false
  return true
}
