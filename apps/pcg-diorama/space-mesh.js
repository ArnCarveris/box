import {commons} from './commons.js'
import {mul,mix,point3,random,color,distance,sub,norm} from './geometry.js'
import {extrude,rectangle,disk,sweep,patch} from './primitives.js'
import {kit,rope,iron,teal,glass,ink,amber,cyan,white,clay,bone,alloy,gold,tar,pink,red} from './metro-kit.js'
import {enclosure,salvage} from './salvage.js'

const lawn=color('63994b'),leaf=color('357842'),lip=color('a0a594'),path=color('c8b089')
const wood=color('ad6941'),earth=color('695444'),paving=color('c2b7a6'),gravel=color('796c63')
const frame=(p,dir)=>({p,dir,out:[-dir[1],dir[0]],a:Math.atan2(dir[1],dir[0])})

function planting(m,f,item,seed,urban){
  const {box,beam,pos}=kit(m,f),{p,r,h,type}=item
  const tree=type==='tree',raised=urban||type==='planter'
  const shape=radius=>raised?rectangle(f,radius*2,radius*1.45,.12):disk(p,radius,10)
  const width=tree?.78:r*.79,y=raised?.62:.26
  extrude(m,shape(width),.16,y-.16,raised?lip:clay,4,.06)
  extrude(m,shape(width-.08),y,.02,earth)
  if(raised)for(const k of [-1,1])box(0,y-.11,k*width*.727,width*1.76,.035,.025,cyan,11)
  if(tree){
    const base=h*.46,tint=mix(leaf,color('a5bc52'),random(seed)*.59)
    beam([0,y,0],[0,base+.65,0],.17,earth,8,.074)
    for(let i=0;i<8;i++){
      const a=2.4*i+seed,k=i<6?.5:.22
      const x=Math.sin(a)*r*k,z=Math.cos(a)*r*k
      const level=base+(h-base)*(.31+i*.069)
      beam([0,base-.45+i*.094,0],[x,level,z],.079,earth,6,.027)
      const c=mul(tint,.69+.49*random(i,seed))
      for(let j=0;j<6;j++){
        const angle=j*Math.PI/3+seed,t=j/6
        const dx=Math.cos(angle)*r*.51,dz=Math.sin(angle)*r*.51
        const y=h*.194,u=Math.sin(j*4.6)*.46
        const at=(a,b)=>pos(x+dx*a-dz*u*b,level+y*b,z+dz*a+dx*u*b)
        m.strip(at(-1,-1),at(-1,1),at(1,1),at(1,-1),mul(c,.93+t*.37),64,-1,-1,1,1)
      }
      m.strip(pos(x-.61,level,z-.61),pos(x-.61,level,z+.61),pos(x+.61,level,z+.61),pos(x+.61,level,z-.61),c,64,-1,-1,1,1)
    }
  }
  for(let i=0;i<16;i++){
    const a=i*2.4,x=Math.sin(a)*width*.69,z=Math.cos(a)*width*(raised?.47:.67)
    const top=y+.12+random(seed,i)*(tree?.19:.41)
    beam([x*.85,y,z*.85],[x,top,z],.118,mul(leaf,.73+.72*random(i,seed)),5,.051)
    if(i%3===1)beam([x,top,z],[x,top+.071,z],.046,[pink,gold,bone][seed%3],6,.089)
  }
}

function furniture(m,item,seed,urban){
  const {p,h,r,dir,type}=item,f=frame(p,dir),{box,beam,lamp,pos,text,sign}=kit(m,f)
  if(['tree','shrub','planter'].includes(type))planting(m,f,item,seed,urban)
  else if(type==='bench'){
    for(const k of [-1,1]){
      const x=k*.71
      box(x,.39,0,.092,.46,.53,iron,3)
      box(x,.77,-.24,.086,.93,.083,iron,3)
      box(x,.82,.18,.064,.36,.065,iron,3)
      box(x,.99,0,.083,.067,.55,alloy,3)
    }
    for(let j=-1;j<=1;j++)box(0,.65,j*.18,1.82,.086,.16,wood)
    for(let j=0;j<3;j++)box(0,.83+.147*j,-.185,1.82,.119,.076,wood)
    if(urban)box(0,.49,0,1.38,.043,.42,cyan,11)
  }else if(type==='bin'){
    const w=r*1.58,c=[teal,iron,color('446653')][seed%3]
    extrude(m,rectangle(f,w,r,.12),.34,.86,c,3,.064)
    box(0,1.19,0,w+.04,.11,r+.07,ink)
    for(let j=-3;j<=3;j++)box(j*w*.13,1.259,0,.043,.05,r*.83,iron)
    box(0,.92,r*.508,w*.41,.18,.024,bone)
    box(0,.92,r*.53,w*.29,.024,.021,red)
    for(const k of [-1,1]){
      box(k*w*.36,.75,0,.042,.66,r+.036,mul(c,.81))
      box(k*w*.485,1,0,.11,.08,r*.63,iron)
      for(const z of [-1,1])beam([k*w*.31,.258,z*r*.31],[k*w*.41,.258,z*r*.31],.098,ink,8)
    }
  }else if(type==='bags'){
    for(let j=0;j<4;j++){
      const x=j===3?0:Math.sin(j*2.09)*r*.51,z=j===3?0:Math.cos(j*2.09)*r*.51
      const y=j===3?.89:.44
      const c=j===1?iron:tar
      m.gem(pos(x,y,z),[r*.46,.5,r*.46],c,8)
      beam([x,y+.34,z],[x+.08,y+.5,z],.05,c,6,.113)
      box(x,y+.37,z,.133,.036,.12,teal)
    }
  }else if(type==='cartons'){
    for(let j=0;j<5;j++){
      const x=((j%2)-.5)*r*.91,z=j===4?0:(Math.floor(j/2)-.5)*r*.53
      const y=j===4?.91:.41
      box(x,y,z,r*.87,.485,r*.48,j%2?wood:color('b18b63'))
      box(x,y,z,.082,.49,r*.49,bone)
      box(x+r*.18,y+.062,z,r*.21,.113,r*.5,white)
    }
  }else if(type==='bollard'){
    beam([0,.17,0],[0,.76,0],.099,iron,8,.084)
    beam([0,.68,0],[0,.76,0],.091,urban?cyan:amber,8)
    beam([0,.76,0],[0,.79,0],.104,alloy,8)
  }else if(type==='panel'){
    box(0,.99,0,.42,1.66,.22,iron,3)
    box(0,1.12,.13,.37,.69,.097,teal,3)
    box(0,1.22,.186,.27,.22,.036,ink)
    text(0,1.21,.21,.23,.15,17,amber)
    for(let i=0;i<4;i++)box(0,1.51+i*.065,.13,.32,.031,.038,tar)
    for(const x of [-.11,0,.11])beam([x,.18,.14],[x,.82,.14],.025,x===0?red:alloy)
  }else if(type==='litter'){
    for(let j=0;j<5;j++){
      const x=random(j,seed)*.25-.125,z=random(seed,j)*.29-.145
      if(j<3)box(x,.176+.007*j,z,.16,.01,.124,bone,0,.05)
      else beam([x,.18,z],[x+.05,.27,z],.043,j===3?red:alloy,8)
    }
  }else if(type==='drain'){
    box(0,.174,0,.41,.026,.39,ink)
    for(let j=-3;j<=3;j++)box(j*.053,.193,0,.023,.024,.37,alloy)
  }else if(type==='lamp'){
    beam([0,.16,0],[0,h,0],.067,iron)
    beam([0,.16,0],[0,.71,0],.12,tar,8,.087)
    box(0,h-.41,0,.16,.64,.16,urban?cyan:amber,11)
    box(0,h-.075,0,.325,.096,.32,iron,3)
    for(const k of [-1,1])box(.087*k,h-.41,.087*k,.026,.68,.026,iron)
    lamp(0,h-.44,.25,urban?cyan:amber,5.4)
  }else if(type==='fountain'){
    for(const [radius,y,t,c,mat] of [[2.04,.16,.38,iron,4],[2.07,.54,.042,cyan,11],[2.08,.59,.12,paving,4],[1.82,.71,.018,glass,3],[.68,.72,.38,alloy,3]]){
      extrude(m,disk(p,radius,24),y,t,c,mat,.04)
    }
    for(let i=0;i<10;i++){
      const a=i*Math.PI*.2,x=Math.sin(a),z=Math.cos(a)
      beam([x*1.61,.74,z*1.61],[x*1.61,1.31,z*1.61],.037,cyan,5,.009)
      beam([x*.5,1.1,z*.5],[z*.85,3.43,-x*.85],.116,i%2?gold:alloy,8,.041)
    }
    m.gem(pos(0,3.05,0),[.42,.73,.42],cyan)
    lamp(0,2.64,0,cyan,8)
  }else if(type==='kiosk'){
    extrude(m,rectangle(f,1.7,1.45,.19),.15,1.04,iron,3,.08)
    box(0,1.7,0,1.51,1.31,1.3,glass,6)
    box(0,2.4,0,2.04,.13,1.8,teal,3)
    for(const k of [-1,1]){
      box(0,2.31,k*.86,2.01,.082,.094,cyan,11)
      box(k*.68,1.58,0,.1,1.58,1.41,alloy)
    }
    box(0,1.15,.73,1.75,.093,.51,bone)
    text(0,1.95,.68,1.15,.39,30,white)
    sign(0,1.52,.68,1.16,.37,seed%8,.81)
    lamp(0,2.01,.99,cyan,4)
    patch(m,(u,v)=>pos((u-.5)*2,2.46+.35*Math.sin(Math.PI*u),1.8*(v-.5)),8,1,alloy,3)
  }else if(!commons(m,f,type,seed))salvage(m,f,item,seed)
}
export function placeMesh(m,zone,opt){
  const {kind,source}=zone
  const selected=source&&opt.selected===source.id
  m.ghost=!!source&&opt.preview===source.id
  const green=kind==='park'||kind==='garden',plaza=kind==='plaza',alley=kind==='alley'
  const soil=kind==='yard'||kind==='railside'
  if(!zone.natural)for(const cell of zone.cells)extrude(m,cell,.012,.15,green?lawn:soil?gravel:plaza?paving:iron,green||soil?5:2)
  if(zone.path){
    const width=alley?.44:.75
    sweep(m,zone.path.map(p=>point3(p,.165)),t=>{
      const x=width*(1+.16*Math.abs(t*2-1)**6)
      return [[-x,-.02],[x,-.02],[x,.031],[-x,.031]]
    },green?path:plaza?iron:alloy,2)
  }
  if(alley&&zone.sockets){
    const [a,b]=zone.sockets,len=distance(a,b),f=frame(a,norm(sub(b,a)))
    const {box,beam,pos,text}=kit(m,f)
    if(zone.utility){
      const [x,z,end]=zone.utility
      const w=end-x
      for(const v of [x,end]){
        box(v,1.13,z,.12,1.94,.12,tar)
        box(v,2.06,z,.17,.081,.17,amber,11)
      }
      rope(m,pos(x,1.93,z),pos(end,1.93,z),.32,.021,ink)
      for(let j=0;j<3;j++){
        const y=.45+j*.192
        beam([x,y,z],[end,y,z],.069,j===1?clay:alloy,8)
        for(let u=x+.4;u<end;u+=1.73)beam([u,y,z],[u+.078,y,z],.087,iron,8)
      }
      for(let u=x+.47;u<end;u+=2.88)box(u,.72,z,.081,1.09,.18,iron)
      if(w>2.8){
        const side=Math.sign(z)
        box(x+.57,1.48,z,.97,.94,.16,tar)
        box(x+.57,1.45,z,.85,.77,.185,teal)
        for(let k=0;k<6;k++)box(x+.57,1.21+k*.061,z,.64,.034,.2,iron)
        text(x+.57,1.71,z-side*.107,.57,.16,46,amber)
      }
    }
    for(const k of [-1,1]){
      box(len/2,.199,k*.394,len,.009,.038,tar)
      for(let x=.4;x<len-.32;x+=1.31)box(x,.205,k*.395,.34,.01,.038,gold)
    }
    for(let x=.93;x<len-.57;x+=4.3){
      box(x,.197,0,.32,.014,.57,ink)
      for(let i=-3;i<=3;i++)box(x+i*.045,.21,0,.021,.017,.52,iron)
    }
  }
  if(zone.fences)enclosure(m,zone)
  else for(const [a,b] of zone.boundary){
    const r=selected?.13:.052
    m.tube(point3(a,.181),point3(b,.181),r,r,selected?cyan:lip,5)
  }
  for(const [i,item] of zone.items.entries())furniture(m,item,item.seed??zone.seed+i,plaza||kind==='terrace')
  if(zone.natural)m.translateY(-.16)
  m.ghost=false
}
