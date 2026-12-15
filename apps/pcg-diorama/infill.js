import {add,mul,sub,norm,distance,random,atStation,nearest} from './geometry.js'
import {area,contains,centroid} from './primitives.js'
import {parcels,fits} from './parcels.js'
import {metroLandSize} from './metro-bounds.js'

const N=metroLandSize,H=N/2
const side=d=>[-d[1],d[0]]
const saturate=t=>Math.min(1,Math.max(0,t))
const fade=(d,a,b)=>saturate((b-d)/(b-a))
const index=(x,z)=>(Math.floor(z)+H)*N+Math.floor(x)+H

function shelter(mask){
  const cover=new Float32Array(mask.length)
  const depth=new Float32Array(mask.length)
  for(const [dx,dz] of [[1,0],[0,1],[1,1],[1,-1],[1,2],[1,-2],[2,1],[2,-1]]){
    for(const sign of [-1,1]){
      const step=sign*(dx+dz*N),start=step>0?0:mask.length-1
      const gap=Math.hypot(dx,dz)
      for(let i=start;i>=0&&i<mask.length;i+=Math.sign(step)){
        const x=i%N-dx*sign,j=i-step
        const t=mask[i]?0:x<0||x>=N||j<0||j>=mask.length?100:depth[j]+gap
        depth[i]=t
        cover[i]+=fade(t,48,94)
      }
    }
  }
  return cover
}

function field(d){
  const n=N*N
  if(!d.routes.length&&!d.blocks.length)return {map:new Uint8Array(4*n),groups:new Map()}
  const distances=()=>new Float32Array(n).fill(200)
  const first=distances(),second=distances(),road=distances(),track=distances()
  const blocks=[],routes=[],streets=[]
  function stamp(a,b,r,visit){
    const x0=Math.max(-H,Math.floor(Math.min(a[0],b[0])-r)),x1=Math.min(H,Math.ceil(Math.max(a[0],b[0])+r))
    const z0=Math.max(-H,Math.floor(Math.min(a[1],b[1])-r)),z1=Math.min(H,Math.ceil(Math.max(a[1],b[1])+r))
    for(let z=z0;z<z1;z++)for(let x=x0;x<x1;x++)visit(index(x,z),x+.5-a[0],z+.5-a[1])
  }
  for(const b of d.blocks){
    if(b.low>2.15)continue
    stamp(b.p,b.p,Math.hypot(b.w,b.d)/2+48,(i,x,z)=>{
      const u=Math.abs(x*b.dir[0]+z*b.dir[1])-b.w/2,v=Math.abs(x*b.out[0]+z*b.out[1])-b.d/2
      const l=b.o.type==='drum'?Math.hypot(x,z)-b.w/2:Math.hypot(Math.max(0,u),Math.max(0,v))+Math.min(0,Math.max(u,v))
      if(l<first[i]){second[i]=first[i];first[i]=l;blocks[i]=b}
      else if(l<second[i])second[i]=l
    })
  }
  for(const r of d.routes)for(let j=0;j<r.points.length-1;){
    let k=Math.min(j+30,r.points.length-1)
    const a=r.points[j]
    while(k-j>5&&nearest(r.points[(j+k)>>1],[a,r.points[k]]).d>.21)k=(j+k)>>1
    const b=r.points[k]
    const dx=b[0]-a[0],dz=b[1]-a[1],sq=dx*dx+dz*dz||1
    const h=r.deck(r.stations[j]),rise=r.deck(r.stations[k])-h
    stamp(a,b,r.width/2+32,(i,x,z)=>{
      const t=saturate((x*dx+z*dz)/sq)
      const l=Math.sqrt((x-dx*t)**2+(z-dz*t)**2)-r.width/2
      if(r.rail||h+t*rise>2.8){
        if(l<track[i]){track[i]=l;routes[i]=r}
      }else{
        const curb=l-(r.ends ? .6 : 3.54)
        if(curb<road[i]){road[i]=curb;streets[i]=r}
      }
    })
    j=k
  }
  const enclosed=new Uint8Array(n),open=[]
  for(let i=0;i<n;i++)enclosed[i]=first[i]<0||track[i]<0||road[i]<0?0:1
  const cover=shelter(enclosed.map(v=>1-v))
  function visit(i) {
    if(enclosed[i]) {
      open.push(i)
      enclosed[i]=0
    }
  }
  for(let i=0;i<N;i++){
    visit(i)
    visit(n-N+i)
    visit(i*N)
    visit(i*N+N-1)
  }
  for(let k=0;k<open.length;k++){
    const i=open[k],x=i%N
    if(x>0)visit(i-1)
    if(x<N-1)visit(i+1)
    if(i>=N)visit(i-N)
    if(i<n-N)visit(i+N)
  }
  const map=new Uint8Array(n*4),labels=[],groups=new Map(),remote=new Map()
  function interiorHost(x,z){
    const key=index(x&~7,z&~7)
    if(!remote.has(key)){
      let closest,minimum=Infinity
      for(const h of [...d.blocks,...d.routes]){
        const u=h.points?nearest([x,z],h.points).d:distance(h.p,[x,z])
        if(u<minimum){closest=h;minimum=u}
      }
      remote.set(key,closest)
    }
    return remote.get(key)
  }
  for(let i=0;i<n;i++){
    const a=first[i],b=second[i],t=track[i],s=road[i],block=blocks[i],line=routes[i]
    const x=i%N-H,z=Math.floor(i/N)-H
    const edge=Math.min(H-Math.abs(x),H-Math.abs(z))/8
    const around=Math.min(b,t,s)
    const pocket=Math.max(enclosed[i],saturate((cover[i]-6.5)/4.5))
    const strength=Math.min(1,edge,Math.max(pocket,fade(a,10,25),fade(a+around,38,62),fade(t,7,18),fade(s,3,12)))
    if(strength<=0)continue
    const use=block?.o.type
    const housing=use==='flats',plant=use==='works'
    const influence=fade(a,7,23),viaduct=fade(t,1,10),curb=fade(s,0,5)
    const back=fade(Math.min(a,s),3,13)
    const inner=Math.max(pocket,fade(a+around,35,53))
    const wild=saturate((a-13)/19)
    const derelict=plant?influence:(1-back)*inner*(housing?.14:.79)*(1-wild*.9)
    const gravel=Math.max(derelict,viaduct*(line?.rail?1:.35))
    const paving=Math.max(curb*.68,plant?.13:housing?.22:influence,viaduct*(line?.rail?.08:.9))*(1-gravel*.93)
    const green=(1-gravel)*(1-paving)*(housing?1:.79)
    const weight=255*strength
    map[4*i]=green*weight
    map[4*i+1]=gravel*weight
    map[4*i+2]=paving*weight
    map[4*i+3]=viaduct*.56*weight
    if((x&1)||(z&1)||strength<.62||a<-.9||s<-1)continue
    const transit=t<6.5&&line&&(t<1.4||t<a+1)
    const vacant=plant&&a<15||!housing&&inner>.68&&a<24&&Math.min(a,s)>10
    const kind=transit?line.rail?'railside':'underpass':vacant?'yard':a<12?housing?'court':'terrace':'greenbelt'
    const host=transit?line:a<17?block:(s<t?streets[i]:line)??block??interiorHost(x,z)
    const id=host.o.id
    const key=kind+'/'+id
    if(!groups.has(key))groups.set(key,{key,id,kind,host,rects:[]})
    labels[i]=groups.get(key)
  }
  let last=new Map()
  for(let z=-H;z<H;z+=2){
    const next=new Map()
    for(let x=-H;x<H;){
      const group=labels[index(x,z)]
      if(!group){x+=2;continue}
      let end=x+2
      while(end<H&&labels[index(end,z)]===group)end+=2
      const key=group.key+'/'+x+'/'+end
      let rect=last.get(key)
      if(rect)rect[2][1]=rect[3][1]=z+2
      else{
        rect=[[x,z],[end,z],[end,z+2],[x,z+2]]
        group.rects.push(rect)
      }
      next.set(key,rect)
      x=end
    }
    last=next
  }
  const scratch=new Uint8Array(map.length)
  for(const stride of [4,N*4]){
    const src=stride===4?map:scratch,dst=stride===4?scratch:map
    for(let j=2*stride;j<src.length-2*stride;j++){
      dst[j]=(src[j-2*stride]+src[j+2*stride]+4*(src[j-stride]+src[j+stride])+6*src[j])>>4
    }
  }
  function shade(p,r,w){
    stamp(p,p,r,(i,x,z)=>{
      map[i*4+3]=Math.min(255,map[i*4+3]+w*saturate(1-(x*x+z*z)/(r*r)))
    })
  }
  for(const p of d.piers)shade(p.p,3,120)
  return {map,groups,shade}
}

const kits={
  court:['tree','pergola','tree','allotment','bikes','bench','allotment','shrub'],
  terrace:['cafe','kiosk','tree','directory','cafe','planter','bench','bikes'],
  greenbelt:['tree','tree','thicket','bench','thicket','tree','thicket'],
  railside:['reel','ties','cabinet','rails','conduit','reel','ties'],
  underpass:['barrier','drums','cabinet','conduit','barrier','pipes','cone'],
  yard:['pallets','pipes','skip','blocks','scrap','drums','skip','pallets']
}
const sizes={thicket:[1.18,1.35],pergola:[2.2,3.1],allotment:[1.38,1.4],bikes:[1.32,1.42],cafe:[1.65,3.2],directory:[.73,3.1],kiosk:[1.6,3],tree:[1.56,5.2],shrub:[.81,1.1],bench:[1.05,1.23],planter:[1.07,1.2],lamp:[.33,3.5],weeds:[.43,.92],cone:[.4,1],rails:[1.56,1],ties:[1.56,1],cabinet:[.86,2],reel:[.9,1.9],skip:[1.64,1.76],conduit:[1.46,2],litter:[.21,.3]}
function furnish(space,zone,host,shade){
  const {seed,kind,items,fences,cells}=zone
  const line=host.points&&host,green=['court','terrace','greenbelt'].includes(kind)
  const overhead=space.query(cells.flat(),.3,7).filter(t=>t.low>2.14)
  const center=centroid(zone.poly)
  const buildingBounds=cells.flat().flatMap(([x,z])=>[[x-2,z-2],[x+2,z+2]])
  const buildings=space.query(buildingBounds,0,2.15).filter(t=>t.kind==='Building')
  function reject(p,type,why){
    zone.rejected.push({p,type,why})
    return false
  }
  const heading=p=>{
    if(!line)return host.dir
    const i=nearest(p,line.points).segment
    return norm(sub(line.points[i+1],line.points[i]))
  }
  zone.dir=heading(center)
  function place(p,type,dir,salt){
    const [r,h]=sizes[type]??[1.18,1.9]
    if(!fits(zone,p,r+.09))return reject(p,type,'Outside boundary')
    if(buildings.some(t=>contains(t.poly,p,-r-1.74)))return reject(p,type,'Facade access')
    if(items.some(t=>distance(p,t.p)<r+t.r+.19))return reject(p,type,'Occupied')
    const item={id:zone.id+'/'+salt,p,r,h,type,dir,seed:Math.floor(random(seed,salt)*100000)}
    const hit=overhead.find(t=>t.low<h+.15&&contains(t.poly,p,-r))
    if(hit){zone.rejected.push({...item,why:'Blocked by '+hit.id});return false}
    if(fences.some(span=>nearest(p,span).d<r+.18))return reject(p,type,'Fence')
    items.push(item)
    shade(p,r+.8,green?78:126)
    return true
  }
  function fence(a,b){
    const n=Math.ceil(distance(a,b)/.42)
    for(let i=0;i<=n;i++){
      const p=add(a,mul(sub(b,a),i/n))
      if(!fits(zone,p,.25)||buildings.some(t=>contains(t.poly,p,-1.74)))return
    }
    fences.push([a,b])
  }
  if(line&&!green){
    for(const k of [-1,1]){
      let prev
      for(let s=1;s<=line.length;s+=2.6){
        const {p,dir}=atStation(line,s)
        const q=add(p,mul(side(dir),k*(line.width/2+4.1)))
        if(prev&&s%31>4)fence(prev,q)
        prev=q
      }
    }
  }
  const points=new Map(),step=green?4.25:3.65
  for(const cell of cells){
    const x=cell.map(p=>p[0]/step),z=cell.map(p=>p[1]/step)
    for(let i=Math.floor(Math.min(...x));i<=Math.max(...x);i++)for(let j=Math.floor(Math.min(...z));j<=Math.max(...z);j++){
      const salt=(j+80)*173+i+80
      const a=random(salt,seed),b=random(seed,salt)
      points.set(salt,{salt,p:[(i+.16+.68*a)*step,(j+.16+.68*b)*step],rank:random(seed+3,salt)})
    }
  }
  const candidates=[...points.values()].sort((a,b)=>a.rank-b.rank)
  if(kind==='yard'){
    const v=side(zone.dir)
    const origin=[center,...candidates.map(c=>c.p)].find(p=>fits(zone,p,4.2))??center
    const at=(x,z)=>add(origin,add(mul(zone.dir,x),mul(v,z)))
    for(const k of [-1,1])for(let j=-3;j<3;j++){
      if(j!==0||k===1)fence(at(j*2.5,k*3.8),at((j+1)*2.5,k*3.8))
      if(j>=-2&&j<2)fence(at(k*7.5,j*1.9),at(k*7.5,(j+1)*1.9))
    }
  }
  const list=kits[kind]
  function accessories(p,v,salt,rank){
    const fitting=items.at(-1).type
    const next={pergola:'allotment',allotment:'allotment',cafe:'cafe',kiosk:'directory',barrier:'cone',reel:'cabinet',skip:'pallets',ties:'rails'}[fitting]
    if(!next||rank>.45)return
    const spacing=items.at(-1).r+(sizes[next]?.[0]??1.18)+.59
    for(const k of [-1,1]){
      const q=add(p,mul(v,k*spacing))
      if(place(q,next,v,50000+salt))break
    }
  }
  for(const {salt,p,rank} of [{salt:0,p:center,rank:0},...candidates]){
    const cluster=random(Math.floor(p[0]/10)+seed,Math.floor(p[1]/10))
    if(rank>.54+.55*cluster)continue
    const dir=heading(p),a=kind==='yard'?(random(salt+5,seed)-.5)*.88:0
    const v=add(mul(dir,Math.cos(a)),mul(side(dir),Math.sin(a)))
    const choice=items.length?Math.floor(random(seed+17,salt)*list.length):kind==='court'?1:0
    let type=list[choice]
    if(kind==='greenbelt'&&cluster<.37)type='thicket'
    if(place(p,type,v,salt))accessories(p,v,salt,rank)
    else if(rank<.59){
      const low={terrace:'planter',greenbelt:'weeds',court:'shrub',underpass:'cone'}
      const small=green&&rank<.11?'lamp':low[kind]??'weeds'
      place(p,small,v,salt)
    }
    if(!green&&cluster>.38){
      const q=add(p,mul(side(v),1.9))
      place(q,rank<.16?'scrap':'weeds',v,-salt-1)
    }
  }
}

const solutions=new WeakMap()

export function infill(d,space){
  const key=JSON.stringify(space.records.map(r=>[r.id,r.kind,r.poly,r.low,r.high,r.owners]))
  const previous=solutions.get(d.routes)
  if(previous?.key===key)return previous.result
  const {groups,map,shade}=field(d),zones=[]
  for(const {key,id,kind,host,rects} of groups.values()){
    const regions=[],constraints=new Set()
    for(const rect of rects){
      const clipped=space.available(rect,0,2.15)
      for(const b of clipped.blockers)for(const owner of b.owners)if(owner!==id)constraints.add(owner)
      for(const c of clipped.regions)if(area(c)>.005)regions.push(c)
    }
    for(const [i,g] of parcels(regions).entries()){
      if(g.size<7)continue
      const zone={...g,kind,id:key+'/'+i,seed:id*41,natural:true,owners:[id],items:[],fences:[],rejected:[]}
      furnish(space,zone,host,shade)
      if(zone.items.length||zone.fences.length){
        zone.owners.push(...constraints)
        zones.push(zone)
      }
    }
  }
  const result={zones,landMap:map}
  solutions.set(d.routes,{key,result})
  return result
}
