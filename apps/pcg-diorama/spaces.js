import {infill} from './infill.js'
import {add,sub,dot,mul,mix,norm,distance,nearest,random,intersection} from './geometry.js'
import {blockEnvelope,parcels,fits} from './parcels.js'
import {offset} from './layout.js'
import {Space,area,centroid,rectangle,disk,contains,inset} from './primitives.js'
import {surfaceRoute,fillet} from './surface-route.js'

const side=u=>[-u[1],u[0]]
const basis=(p,dir)=>({p,dir,out:side(dir),a:Math.atan2(dir[1],dir[0])})
const span=(a,b)=>basis(mix(a,b,.5),norm(sub(b,a)))
const faces=b=>[b.dir,b.out,mul(b.dir,-1),mul(b.out,-1)].map((n,i)=>{
  const p=add(b.p,mul(n,(i%2?b.d:b.w)/2))
  return {...basis(p,[n[1],-n[0]]),w:i%2?b.w:b.d}
})

export const isPublic=o=>o?.type==='park'||o?.type==='plaza'
export function park(id,x,z,rotation=0,type='park'){
  return {id,type,x,z,w:21,d:16,rotation,seed:id%93+1,density:type==='park'?74:42,y:0,fill:true}
}
function reserveSources(space,d){
  for(const b of d.blocks){
    const id=b.o.id
    const poly=b.o.type==='drum'?disk(b.p,b.w/2+.55):rectangle(b,b.w+.56,b.d+.56)
    space.reserve('block/'+id,'Building',poly,b.low,b.high,[id])
    for(const [i,p] of b.feet.entries())space.reserve('foot/'+id+'/'+i,'Footing',disk(p,1.45,8),0,b.low,[id])
  }
  for(const r of d.routes){
    function interval(i,j){
      const a=r.points[i],b=r.points[j],l=distance(a,b)
      const y=r.deck(r.stations[i]),z=r.deck(r.stations[j])
      let low=Math.min(y,z),high=Math.max(y,z)
      for(let k=i+1;k<j;k++){
        const deck=r.deck(r.stations[k])
        low=Math.min(low,deck)
        high=Math.max(high,deck)
        if(high-low>.62||nearest(r.points[k],[a,b]).d>.14){
          const mid=(i+j)>>1
          interval(i,mid)
          interval(mid,j)
          return
        }
      }
      const w=r.width+(r.rail?1.2:low<2&&!r.ends?7.45:1.6)
      space.reserve('route/'+r.id+'/'+i,r.rail?'Rail clearance':'Road clearance',rectangle(span(a,b),l+.68,w),low-1.4,high+r.head,[r.id])
    }
    interval(0,r.points.length-1)
  }
  for(const [i,p] of d.piers.entries())space.reserve('pier/'+i,'Pier',disk(p.p,1.52,10),0,p.y,[p.r.id])
  for(const [i,l] of d.links.entries())space.reserve('bridge/'+i,'Bridge',rectangle(l,l.len,3.6),l.y-1.8,l.y+3,l.owners)
}
function gap(a,b){
  for(const f of faces(a))for(const g of faces(b)){
    if(dot(f.out,g.out)>-.7)continue
    const delta=sub(g.p,f.p),z=dot(delta,f.out),x=dot(delta,f.dir)
    if(z<2||z>55)continue
    const edge=g.w*Math.abs(dot(f.dir,g.dir))/2
    let lo=Math.max(-f.w/2,x-edge)+.27,hi=Math.min(f.w/2,x+edge)-.27
    if(hi-lo<4)continue
    const end=u=>z+(u-x)*dot(g.dir,f.out)/dot(g.dir,f.dir)-.4
    const rise=end(hi)-end(lo)
    if(Math.max(end(lo),end(hi))<1.7)continue
    if(end(lo)<1.7)lo+=(hi-lo)*(1.7-end(lo))/rise
    if(end(hi)<1.7)hi-=(hi-lo)*(end(hi)-1.7)/rise
    if(hi-lo<4)continue
    const poly=[offset(f,lo,.39),offset(f,hi,.39),offset(f,hi,end(hi)),offset(f,lo,end(lo))]
    return {poly,dir:f.dir,kind:z<6.8?'alley':z<10&&[a,b].every(t=>['office','club','flats'].includes(t.o.type))?'garden':'yard',width:z,owners:[a.o.id,b.o.id],seed:a.o.seed+b.o.seed,mode:a.o.spaces?.[b.o.id]??'auto'}
  }
}
function sockets(zone,axis,margin){
  const p=centroid(zone.poly)
  return [-1,1].map(k=>{
    const dir=mul(axis,k),end=add(p,mul(dir,240))
    let t=240
    for(const [a,b] of zone.boundary){
      const hit=intersection(p,end,a,b)
      if(hit)t=Math.min(t,240*hit.t)
    }
    let reach=Math.max(0,t-margin)
    for(let u=.4;u<=reach+.4;u+=.4){
      if(!fits(zone,add(p,mul(dir,Math.min(reach,u))),margin*.94)){
        reach=u-.4
        break
      }
    }
    return add(p,mul(dir,reach))
  })
}
function curb(p,r){
  const hit=nearest(p,r.points)
  const s=r.stations[hit.segment]+hit.t*(r.stations[hit.segment+1]-r.stations[hit.segment])
  if(r.deck(s)>.25||r.crossings.some(c=>Math.abs(c.s-s)<c.gap))return null
  const dir=norm(sub(hit.p,p)),setback=hit.d-r.width/2-3.54
  return {r,dir,setback,p:add(p,mul(dir,setback))}
}
function nearestCurb(p,routes){
  return routes.filter(r=>!r.rail).map(r=>curb(p,r)).filter(Boolean).sort((a,b)=>a.setback-b.setback)[0]
}
const stock={
  yard:['pallets','pipes','scrap','blocks','pallets','scrap'],
  underpass:['barrier','drums','barrier','scrap','drums','pipes'],
  railside:['reel','ties','cabinet','rails','reel','ties']
}
function fences(zone,routes){
  const spans=[]
  let gate=-1,score=-Infinity
  const {boundary,kind,dir}=zone
  for(const [i,[a,b]] of boundary.entries()){
    const len=distance(a,b)
    if(len<2.1||kind!=='yard'&&Math.abs(dot(norm(sub(a,b)),dir))<.82)continue
    const road=nearestCurb(mix(a,b,.5),routes)
    const rank=len-(road?Math.min(15,road.setback)*.45:0)
    if(rank>score){gate=i;score=rank}
    spans.push({a,b,i})
  }
  return spans.flatMap(({a,b,i})=>{
    if(i!==gate)return [[a,b]]
    const t=.5-1.45/distance(a,b)
    return t>.16?[[a,mix(a,b,t)],[mix(a,b,1-t),b]]:[]
  })
}
function populate(space,zone,routes){
  const {poly,dir,kind,seed,density,cells}=zone
  const f=basis(centroid(poly),dir),all=cells.flat()
  const range=v=>{
    const values=all.map(p=>dot(sub(p,f.p),v))
    return [Math.min(...values),Math.max(...values)]
  }
  const [left,right]=range(dir),[back,front]=range(f.out)
  const items=[],rejected=[],alley=kind==='alley',plaza=kind==='plaza',industrial=stock[kind]
  const aisle=alley?.54:.84
  const overhead=space.query(all,.3,8).filter(t=>t.low>2.14)
  const blockers=new Set(zone.owners)
  function place(type,p,r,h,heading,id){
    let why=''
    if(!fits(zone,p,r+.08))why='Outside boundary'
    else{
      const hit=overhead.find(t=>contains(t.poly,p,-r)&&t.low<h+.15)
      if(hit){
        why='Blocked by '+hit.id
        for(const id of hit.owners)blockers.add(id)
      }else if(items.some(t=>distance(t.p,p)<r+t.r+.17))why='Occupied'
      else if(zone.path&&nearest(p,zone.path).d<r+aisle)why='Walking route'
    }
    const item={id:zone.id+'/'+id,type,p,r,h,dir:heading}
    if(why){rejected.push({...item,why});return false}
    items.push(item)
    return true
  }
  const [a,b]=industrial?[f.p,f.p]:sockets(zone,dir,alley?.55:1)
  if(alley){
    const shift=mul(f.out,-Math.min(.89,Math.max(0,-back-(front-back>3.8?1.26:.84))))
    for(const q of [a,b]){
      const v=add(q,shift)
      if(fits(zone,v,.49)){q[0]=v[0];q[1]=v[1]}
    }
  }
  if(plaza&&distance(a,b)>8)place('fountain',f.p,2.1,3.65,dir,'center')
  if(distance(a,b)>1.7){
    const safe=p=>fits(zone,p,.43)&&items.every(t=>distance(t.p,p)>t.r+1.24)
    let path=[a,b]
    if(items.length){
      const route=surfaceRoute(a,b,p=>safe(p)?0:null,Math.max(.49,distance(a,b)/95))
      const curved=route.length>1?fillet(route,.74):[]
      if(curved.length>1&&nearest(f.p,curved).d>items[0].r+aisle)path=curved
      else rejected.push({...items.pop(),why:'Blocks access'})
    }
    if(!alley&&!plaza&&distance(a,b)>12){
      const length=distance(a,b)
      const bend=[a]
      for(let j=1;j<14;j++)bend.push(add(mix(a,b,j/14),mul(f.out,Math.min(1.94,length*.06)*Math.sin(j*Math.PI/7))))
      bend.push(b)
      if(bend.every(p=>fits(zone,p,.87)))path=bend
    }
    const ends=[a,b]
    for(const [i,p] of ends.entries()){
      const foot=nearestCurb(p,routes)
      if(!foot||foot.setback<.05||foot.setback>2.6||dot(foot.dir,dir)*(i?1:-1)<.8)continue
      const strip=rectangle(span(p,foot.p),foot.setback,aisle*2)
      if(space.available(strip,0,2.15).blockers.some(r=>r.owners[0]!==foot.r.id))continue
      ends[i]=foot.p
      if(i)path.push(foot.p)
      else path.unshift(foot.p)
      blockers.add(foot.r.id)
    }
    zone.sockets=ends
    zone.path=path
  }
  if(plaza&&!items.length){
    for(const k of [1,-1])if(place('fountain',offset(f,0,k*3.5),2.1,3.65,dir,'feature/'+k))break
  }
  if(industrial){
    zone.fences=fences(zone,routes)
    const rows=kind==='railside'
    const center=rows?'reel':kind==='underpass'?'barrier':'pallets'
    place(center,f.p,rows?.86:1.17,1.9,dir,'anchor')
    const step=rows?3.45:3.1
    for(let i=Math.ceil(left/step);i<=right/step;i++)for(let j=Math.ceil(back/2.65);j<=front/2.65;j++){
      const roll=random(seed+i,j),cluster=random(seed+Math.floor(i/2),Math.floor(j/2))
      if(roll>.28+cluster*.91||cluster<.14)continue
      const jitter=rows?.44:1.86
      const p=offset(f,i*step+jitter*(roll-.5),j*2.65+(random(seed+j,i)-.5)*jitter)
      const type=industrial[Math.floor((.49*cluster+.51*random(seed+i*4,j+1))*industrial.length)]
      const a=f.a+(rows?.045:1.14)*(random(i,j+seed)-.5)
      const heading=[Math.cos(a),Math.sin(a)]
      const radius=type==='rails'||type==='ties'?1.51:type==='reel'||type==='cabinet'?.86:1.17
      const id=i+'/'+j
      if(!place(type,p,radius,1.9,heading,id))place(rows?'cabinet':kind==='underpass'?'drums':'scrap',p,.63,1.9,heading,id+'/small')
    }
    for(const [i,[a,b]] of zone.fences.entries()){
      const count=Math.ceil(distance(a,b)/3.4)
      const v=norm(sub(b,a))
      for(let j=0;j<count;j++){
        const p=add(mix(a,b,(j+.5)/count),mul(side(v),.57))
        const type=kind==='underpass'?'cone':'weeds'
        place(type,p,.4,.91,v,'rim/'+i+'/'+j)
      }
    }
  }else if(alley){
    if(zone.sockets){
      const [u,v]=zone.sockets,axis=norm(sub(v,u))
      const wall=basis(u,axis),z=back-dot(sub(u,f.p),f.out)+.18
      const x=left-dot(sub(u,f.p),dir)+.4,end=x+right-left-.8
      const rack=rectangle({...wall,p:offset(wall,(x+end)/2,z)},end-x,.28)
      if(z<-.56&&rack.every(p=>fits(zone,p,0)))zone.utility=[x,z,end]
    }
    const r=Math.min(.83,Math.max(.38,(front-back-1.55)*.45))
    for(let i=Math.ceil(left/2.26);i<=right/2.26;i++){
      const type=i===0?'bin':['bags','bin','cartons','cabinet'][Math.floor(random(seed,i)*4)]
      const p=offset(f,i*2.26,front-r-.12)
      place(type,p,r,1.9,mul(dir,-1),'bay/'+i)
      const lamp=i%3===0
      const typeWall=lamp?'lamp':i%2?'drain':'panel'
      place(typeWall,offset(f,i*2.26,back+.4),.29,lamp?3.4:typeWall==='panel'?1.95:.25,dir,'wall/'+i)
    }
    for(let i=Math.ceil(left/2.26);i<right/2.26;i++){
      const z=front-.27-.42*random(i,seed)
      place('litter',offset(f,i*2.26+1.13,z),.18,.32,dir,'litter/'+i)
    }
  }else{
    if(zone.path){
      let next=2.5
      for(let i=1;i<zone.path.length;i++){
        const a=zone.path[i-1],b=zone.path[i],l=distance(a,b),v=norm(sub(b,a))
        for(;next<l;next+=5.5){
          const p=add(a,mul(v,next))
          for(const k of [-1,1])place('bollard',add(p,mul(side(v),1.21*k)),.15,.82,v,'walk/'+i+'/'+next+'/'+k)
        }
        next-=l
      }
    }
    const step=plaza?4.9:4.1
    for(const [i,[a,b]] of zone.boundary.entries()){
      const n=Math.floor(distance(a,b)/step),heading=norm(sub(b,a))
      for(let j=0;j<n;j++){
        const q=mix(a,b,(j+.5)/n),id='edge/'+i+'/'+j
        const roll=random(i+seed,j)
        const type=plaza&&j%4===1?'kiosk':j%3===0?'bench':roll<density/100?'tree':'planter'
        const r=type==='kiosk'?1.5:type==='tree'?1.43:1.03
        const p=add(q,mul(side(heading),r+.18))
        place(type,p,r,type==='tree'?4+random(seed+j,i)*2:type==='kiosk'?2.9:1.25,heading,id)
        if(j%2===0)place('lamp',add(p,mul(heading,1.69)),.28,3.4,heading,id+'/light')
      }
    }
    for(let i=Math.ceil(left/step);i<=right/step;i++)for(let j=Math.ceil(back/step);j<=front/step;j++){
      const roll=random(seed+i,j),id='in/'+i+'/'+j
      if(plaza&&roll>.34)continue
      const p=offset(f,i*step+(plaza?0:random(seed+j,i)-.5),j*step+(plaza?0:roll-.5))
      const tree=roll<density*(plaza?.002:.01)
      if(!tree||!place('tree',p,1.53,4+random(seed-i,j)*2,dir,id)){
        if(plaza||roll>.7)place(plaza?'planter':'shrub',p,plaza?1.04:.81,1.21,dir,id+'/low')
      }
    }
  }
  return {...zone,items,rejected,owners:[...blockers]}
}

export function publicSpaces(d,parks,preview){
  const space=new Space(),places=[],rejected=[],edges=d.relations.slice()
  reserveSources(space,d)
  function claim(id,kind,poly,dir,owners,seed,source=null){
    const {regions,blockers}=space.available(poly,0,2.15)
    const causes=[...new Set([...owners,...blockers.flatMap(b=>b.owners)])]
    const min=source?5:kind==='alley'?7:kind==='garden'?13:24
    const groups=parcels(regions.filter(c=>area(c)>.001))
    const usable=groups.filter(g=>g.size>=min&&g.cells.some(c=>area(inset(c,kind==='alley'?.7:1))>.25))
    const seedPoint=source&&[source.x,source.z]
    const active=seedPoint&&usable.find(g=>g.cells.some(c=>contains(c,seedPoint)))
    const anchored=source&&source.fill!==false
    const parts=anchored&&active?[active]:anchored&&source.id===preview?[]:usable
    if(!parts.length){
      if(source||id.startsWith('gap/'))rejected.push({id,kind,poly,owners:causes,why:blockers.length?'Blocked by '+blockers[0].id:'Insufficient width'})
      return
    }
    for(const [i,group] of parts.entries()){
      const key=i?id+'/'+i:id
      const p=centroid(group.poly)
      const length=v=>{
        const values=group.poly.map(q=>dot(q,v))
        return Math.max(...values)-Math.min(...values)
      }
      const axis=(source||kind==='yard')&&length(dir)<length(side(dir))?side(dir):dir
      const zone=populate(space,{id:key,...group,dir:axis,kind,owners:causes,seed,density:source?.density??70,source},d.routes)
      if(stock[kind]&&!zone.items.length)continue
      places.push(zone)
      for(const [j,c] of group.cells.entries())space.reserve(key+'#'+j,kind,c,0,.25,owners)
      d.note(kind,p,.28,side(axis),key)
      for(const owner of zone.owners)edges.push({from:owner,to:key,p,kind:owners.includes(owner)?'source':'constraint'})
      if(zone.path&&!stock[kind])d.note('walk',p,.32,side(axis),key)
    }
  }
  const solids=d.blocks.filter(b=>b.low<1).sort((a,b)=>a.o.id-b.o.id)
  const byId=new Map(solids.map(b=>[b.o.id,b]))
  const gaps=[]
  for(const a of solids){
    const local=rectangle(a,a.w+112,a.d+112)
    for(const r of space.query(local,0,1)){
      if(r.kind!=='Building'||r.owners[0]<=a.o.id)continue
      const b=byId.get(r.owners[0])
      if(!b)continue
      const g=gap(a,b)
      if(!g)continue
      if([a,b].some(t=>t.o.type==='drum'))g.kind='yard'
      gaps.push(g)
    }
  }
  gaps.sort((a,b)=>a.width-b.width)
  const backs=[]
  for(const b of solids){
    for(const [i,f] of faces(b).entries()){
      let end=85,route
      for(const r of d.routes){
        if(r.rail)continue
        const point=offset(f,0,end)
        for(let j=1;j<r.points.length;j++){
          const hit=intersection(f.p,point,r.points[j-1],r.points[j])
          if(!hit||r.deck(r.stations[j])>3.55)continue
          const reach=distance(f.p,hit.p)
          if(reach<end){end=reach;route=r}
        }
      }
      if(!route||end<route.width/2+8)continue
      const envelope=blockEnvelope({...f,p:offset(f,0,1.5)},b,d.routes,[])
      const bounded=envelope.owners.length>=3
      if(!bounded&&end>45)continue
      const poly=rectangle({...f,p:offset(f,0,end/2)},f.w+(bounded?9:0),end)
      backs.push({id:'rear/'+b.o.id+'/'+i,poly,dir:f.dir,owners:[b.o.id,route.id,...envelope.owners],seed:b.o.seed+i*17})
    }
  }
  const sites=gaps.concat(backs)
  for(const o of parks){
    const a=o.rotation*Math.PI/180,f=basis([o.x,o.z],[Math.cos(a),Math.sin(a)])
    const {poly,dir,owners}=blockEnvelope(f,o,d.routes,sites)
    claim(o.type+'/'+o.id,o.type,poly,dir,[o.id,...owners],o.seed,o)
  }
  for(const g of gaps){
    const {mode,poly,owners,dir,seed,kind}=g,id='gap/'+owners.join('/')
    if(mode==='clear'){
      rejected.push({id,owners,kind,poly,why:'Cleared by author'})
      space.reserve(id,'Cleared',poly,0,.25,owners)
    }else if(mode!=='auto')claim(id,mode,poly,dir,owners,seed)
  }
  for(const g of gaps)if(g.mode==='auto'&&g.kind!=='yard'){
    claim('gap/'+g.owners.join('/'),g.kind,g.poly,g.dir,g.owners,g.seed)
  }
  const {zones,landMap}=infill(d,space)
  for(const zone of zones){
    places.push(zone)
    const p=centroid(zone.poly)
    d.note(zone.kind,p,.28,side(zone.dir),zone.id)
    for(const owner of zone.owners)edges.push({from:owner,to:zone.id,p,kind:owner===zone.owners[0]?'source':'constraint'})
    for(const [j,c] of zone.cells.entries())space.reserve(zone.id+'#'+j,zone.kind,c,0,.25,zone.owners)
  }
  const pairChoices=gaps.filter(g=>g.mode==='auto'&&g.kind==='yard').map(g=>({
    ...g,id:'gap/'+g.owners.join('/'),kind:'context'
  }))
  return {space,places,rejected,edges,landMap,pairChoices}
}
