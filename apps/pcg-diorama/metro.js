import {ramp,connect,trimSection,joinTarget} from './junctions.js'
import {publicSpaces,park,isPublic} from './spaces.js'
import {contains} from './primitives.js'
import {add,sub,mul,mix,norm,distance,dot,point2,clamp,nearest,intersection,spline,atStation,triangleHit,point3,joinOffset} from './geometry.js'
import {profile,constrainGrade} from './profiles.js'
import {footprint,offset,overlaps} from './layout.js'

export const metroTools={select:'Select',street:'Road',highway:'Highway',junction:'Ramp',rail:'Rail',flats:'Housing',club:'Hotel',office:'Tower',drum:'Media',arcade:'Market',stack:'Skyblock',works:'Plant',park:'Park',plaza:'Plaza',erase:'Erase'}
export const metroRules={
  court:['Residential court','Fit shared gardens, pergolas and bicycle racks beside housing'],
  terrace:['Retail terrace','Fit outdoor seating and wayfinding near shopfronts'],
  greenbelt:['Green verge','Soften residual strips with clusters of trees and brush'],
  alley:['Service alley','Fit a walk and containers between close facades'],
  garden:['Pocket park','Use a wider gap for shade and seating'],
  yard:['Vacant lot','Fence unused ground and collect salvaged materials'],
  underpass:['Underpass','Fit road works between viaduct supports'],
  railside:['Rail yard','Lay out track supplies and electrical equipment'],
  plaza:['Plaza','Fit a paved square around existing structures'],
  park:['Park','Trim planted ground around occupied space'],
  walk:['Public path','Join edge sockets around reserved objects'],
  portal:['Transit portal','Bore the swept train clearance through occupied floors'],
  arcadePass:['Street passage','Open a road tunnel through a building'],
  transfer:['Transfer frame','Span the road with girders and outboard columns'],
  lift:['Grade change','Fit a ramp between the pavement and a raised deck'],
  stackRoad:['Grade separation','Raise the upper crossing to clear the lower corridor'],
  pier:['Viaduct pier','Keep columns clear of traffic and building interiors'],
  merge:['Ramp junction','Join the side lane at deck height and interrupt barriers through the merge'],
  crossing:['Intersection','Interrupt curbs and fit crosswalks with traffic lights'],
  track:['Rail guideway','Follow curvature with rails, ties and service walks'],
  frontage:['Commercial base','Subdivide street-facing podiums into lit storefronts'],
  fire:['Fire escape','Fit landings and alternating stair flights to free bays'],
  cooling:['Cooling banks','Cluster condensers, ducts and service lines'],
  bannerAd:['Media wall','Fit artwork to unobstructed facade panels'],
  drumAd:['Wraparound display','Sweep screens and catwalks around cylindrical towers'],
  crownCity:['Rooftop plant','Distribute tanks, antennae and equipment by roof size'],
  spanCity:['Pedestrian bridge','Connect opposing buildings above traffic'],
  pedestrian:['Foot traffic','Place people along shop thresholds away from vehicle lanes'],
  verge:['Streetscape','Fit poles, trees, cars and fencing outside junctions'],
  serviceWire:['Cable bundles','Suspend power lines between consecutive masts'],
  viaduct:['Raised deck','Replace sidewalks with parapets and service channels']
}
export const routeWidths={street:[6,23],highway:[7,24],junction:[3.4,6],rail:[3.8,9]}
export const presetsMetro={street:[13,0],highway:[10,9],junction:[4.5,0],rail:[4.6,11.2]}
export const side=u=>[-u[1],u[0]]
export const frame=(p,dir)=>({p,dir,out:side(dir),a:Math.atan2(dir[1],dir[0])})
export const facing=(p,out)=>frame(p,[out[1],-out[0]])
export function building(id,type,x,z,rotation=0) {
  if(isPublic({type}))return park(id,x,z,rotation,type)
  const [w,d,floors,y]={flats:[24,17,10,0],club:[19,16,6,0],office:[22,23,19,0],drum:[13,13,13,0],arcade:[16,12,2,0],stack:[34,18,7,10],works:[24,20,5,0]}[type]
  return {id,type,x,z,w,d,y,floors,rotation,seed:1+id*31%97,detail:85}
}
export function transit(id,type,points,extra={}) {
  const [width,h]=presetsMetro[type]
  return {id,type,width,h,grade:type==='rail'?9:20,points,...extra}
}
export function meridian() {
  const s=[]
  const way=(type,pts,extra)=>s.push(transit(s.length+1,type,pts,extra))
  const lot=(type,x,z,rotation,extra)=>s.push({...building(s.length+1,type,x,z,rotation),...extra})
  way('street',[[0,99],[0,43],[0,13],[0,-14],[0,-45],[0,-91]],{width:15.5})
  way('street',[[-84,15],[-40,15],[0,15],[42,15],[101,15]],{width:11.5})
  way('rail',[[-92,-21],[-62,-13],[-33,-9],[0,-9],[27,-9],[53,-7],[89,3]])
  way('highway',[[-76,77],[-57,42],[-45,5],[-29,-24],[-4,-30],[33,-29],[68,-44],[87,-72]],{h:18.4,width:9.2})
  way('street',[[33,87],[43,56],[51,26],[56,0],[60,-42],[55,-85]],{heights:[0,0,5,9,9,0],width:10})
  way('street',[[-92,-54],[-49,-54],[0,-54],[38,-54],[93,-54]],{width:12})
  lot('flats',-25,-9,90,{d:23,w:26,floors:11,seed:23})
  lot('flats',24,-9,-90,{d:20,w:27,floors:8,seed:32})
  lot('stack',0,-54,0,{w:48,d:22,y:12,floors:8})
  lot('club',-49,-6,0,{w:22,d:20,floors:5})
  lot('drum',42,-18,0,{w:12,d:12,floors:16})
  lot('club',-21,33,90,{w:18,d:18,floors:5})
  lot('arcade',20,32,-90)
  lot('office',-23,-35,88,{floors:21})
  lot('office',25,-35,-90,{floors:18})
  lot('drum',-42,33,0,{floors:14})
  lot('works',-67,31,180)
  lot('office',-19,57,90,{floors:13,d:15})
  lot('flats',21,55,-90,{d:16})
  lot('works',-77,-22,0,{floors:6})
  lot('office',-68,-76,0)
  lot('office',-39,-73,0,{floors:24})
  lot('drum',-11,-77,0,{floors:18})
  lot('flats',18,-79,0,{floors:17})
  lot('club',73,37,180,{floors:6})
  lot('office',40,0,0,{w:11,d:13,floors:15})
  lot('office',-42,66,90)
  lot('works',42,-69,0)
  lot('flats',77,-17,-90)
  lot('office',77,-74,0)
  lot('arcade',-74,1,0)
  s.push(park(s.length+1,57,68,108))
  lot('drum',-33,88,0,{floors:9})
  lot('plaza',20,79,0)
  way('junction',[[60,-42],[71,-34],[93,-29],[97,-6],[92,8],[76,15]])
  const branch=s.at(-1)
  const routes=s.slice(0,6).map(corridor)
  branch.joins=[0,-1].map(i=>{
    const {id,u}=joinTarget(routes,branch.points.at(i))
    return {id,u}
  })
  return s
}
export function structure(o) {
  const a=o.rotation*Math.PI/180,f=frame([o.x,o.z],[Math.cos(a),Math.sin(a)])
  const high=o.y+5.4+o.floors*3.5
  return {...f,o,w:o.w,d:o.d,low:o.y,high,box:footprint(f.p,f.dir,o.w,o.d,o.y,high),cuts:[],portals:[],links:[],feet:[]}
}
export function corridor(o) {
  const c=profile(o,spline(o.points,o.closed,o.lines))
  const rail=o.type==='rail'
  const r=Object.assign(c,{...o,points:c.points,id:o.id,o,rail,merges:[],lifts:[],crossings:[],holes:[],radius:o.width/2+(rail?.37:1),head:rail?4.75:5.6})
  constrainGrade(r)
  return r
}
export function sample(r,s) {
  const {p,dir}=atStation(r,s)
  return {...frame(p,dir),s,y:r.deck(s)}
}
export function near(r,p) {
  const hit=nearest(p,r.points)
  const s=r.stations[hit.segment]*(1-hit.t)+r.stations[hit.segment+1]*hit.t
  return {...sample(r,s),d:hit.d}
}
export const atGrade=(r,s)=>!r.rail&&r.deck(s)<.26
export const blocked=(r,s,margin=0)=>r.merges.some(c=>Math.abs(c.s-s)<c.gap+margin)||r.crossings.some(c=>Math.abs(c.s-s)<c.gap+margin)||r.holes.some(([a,b])=>s>a-margin&&s<b+margin)
export function signed(b,q) {
  const a=q[0]-b.p[0],c=q[1]-b.p[1],x=Math.abs(a*b.dir[0]+c*b.dir[1]),z=Math.abs(a*b.out[0]+c*b.out[1])
  if(b.o.type==='drum')return Math.hypot(x,z)-b.w/2
  const u=x-b.w/2,w=z-b.d/2
  return Math.min(0,Math.max(u,w))+Math.hypot(Math.max(0,u),Math.max(0,w))
}
export function attach(o,routes) {
  if(isPublic(o))return null
  let best=4.2,snap=null
  for(const r of routes) {
    if(r.rail||r.ends)continue
    const q=near(r,[o.x,o.z])
    if(!atGrade(r,q.s))continue
    const gap=r.width/2+3.9+o.d/2,delta=Math.abs(q.d-gap)
    if(delta>best)continue
    const sign=dot(sub([o.x,o.z],q.p),q.out)>0?1:-1
    const [x,z]=offset(q,0,gap*sign),rotation=Math.round((q.a+(sign>0?Math.PI:0))*180/Math.PI)
    snap={...o,x,z,rotation:rotation>180?rotation-360:rotation}
    best=delta
  }
  return snap
}
function segments(r) {
  const chunks=[]
  for(let i=0;i<r.points.length-1;i+=16){
    const end=Math.min(i+16,r.points.length-1)
    let left=Infinity,right=-Infinity,top=Infinity,bottom=-Infinity
    for(let j=i;j<=end;j++){
      const [x,z]=r.points[j]
      left=Math.min(left,x);right=Math.max(right,x)
      top=Math.min(top,z);bottom=Math.max(bottom,z)
    }
    chunks.push({i,end,left,right,top,bottom})
  }
  return chunks
}
function resolveCrossings(routes,note,base=0) {
  const pairs=[],groups=routes.map(segments)
  for(const [i,a] of routes.entries())for(let j=i+1;j<routes.length;j++) {
    if(j<base)continue
    const b=routes[j],hits=[]
    for(const u of groups[i])for(const v of groups[j]){
      if(u.left>v.right||u.right<v.left||u.top>v.bottom||u.bottom<v.top)continue
      for(let l=u.i;l<u.end;l++)for(let k=v.i;k<v.end;k++){
        const hit=intersection(a.points[l],a.points[l+1],b.points[k],b.points[k+1])
        if(!hit||hits.some(p=>distance(p,hit.p)<1))continue
        hits.push(hit.p)
        const x=near(a,hit.p),z=near(b,hit.p),sin=Math.max(.36,Math.abs(dot(x.dir,z.out)))
        if(b.ends?.some(e=>e.host===a&&Math.abs(e.s-x.s)<15&&(e.k?b.length-z.s:z.s)<17))continue
        const A={r:a,s:x.s,gap:(b.width/2+.34)/sin},B={r:b,s:z.s,gap:(a.width/2+.34)/sin}
        const [up,down]=x.y>z.y||x.y===z.y&&a.rail?[A,B]:[B,A]
        pairs.push({up,down,p:hit.p})
      }
    }
  }
  const surface=q=>atGrade(q.r,q.s)
  const extent=(q,fn)=>Math.max(...[-1,0,1].map(k=>fn(q.r.deck(q.s+k*q.gap))))
  for(let i=0;i<routes.length;i++) {
    let changed=false
    for(const pair of pairs) {
      if(surface(pair.up)&&surface(pair.down))continue
      if(surface(pair.up)&&!pair.up.r.rail)[pair.up,pair.down]=[pair.down,pair.up]
      const {up,down}=pair,{r,s,gap}=up
      const target=extent(down,h=>h)+down.r.head+1.5
      if(-extent(up,h=>-h)>=target-.03)continue
      r.lifts.push({a:s-gap-.45,b:s+gap+.45,target,run:Math.min(25,target*1.6)})
      constrainGrade(r)
      changed=true
    }
    if(!changed)break
  }
  const edges=[]
  for(const {up,down,p} of pairs) {
    edges.push({from:down.r.id,to:up.r.id,p,y:up.r.deck(up.s),kind:surface(up)&&surface(down)?'junction':'overpass'})
    if(surface(up)&&surface(down)){
      for(const {r,s,gap} of [up,down])r.crossings.push({s,gap})
      note('crossing',p,.22)
    }else note('stackRoad',p,up.r.deck(up.s))
  }
  return edges
}
function carve(b,r,note) {
  const reach=r.radius
  if(nearest(b.p,r.points).d>Math.hypot(b.w,b.d)/2+reach+.1)return
  let start=null
  for(let i=0;i<=r.stations.length;i++) {
    const s=r.stations[i]
    if(s!=null&&signed(b,r.points[i])<reach&&r.deck(s)+r.head>b.low&&r.deck(s)-1.4<b.high) {start??=s;continue}
    if(start==null) continue
    const end=r.stations[i-1]
    if(end-start>.25) {
      const a=Math.max(0,start-.42),z=Math.min(r.length,end+.42)
      const steps=Math.max(1,Math.ceil((z-a)/2))
      const fragments=[]
      for(let k=0;k<=steps;k++)fragments.push(sample(r,a+(z-a)*k/steps))
      const cut={r,a,z,fragments}
      b.cuts.push(cut)
      r.holes.push([a,z])
      let count=0
      for(let j=1;j<fragments.length;j++) {
        const A=fragments[j-1],B=fragments[j]
        if((signed(b,A.p)<0)===(signed(b,B.p)<0))continue
        let lo=A.s,hi=B.s
        for(let t=0;t<12;t++){
          const mid=(lo+hi)/2
          if((signed(b,sample(r,mid).p)<0)===(signed(b,A.p)<0))lo=mid
          else hi=mid
        }
        const q=sample(r,(lo+hi)/2)
        const n=sub(q.p,b.p)
        const axis=b.o.type==='drum'?norm(n):Math.abs(dot(n,b.dir))/b.w>Math.abs(dot(n,b.out))/b.d?b.dir:b.out
        const outward=mul(axis,Math.sign(dot(n,axis)))
        const portal={...facing(q.p,outward),r,y:q.y,half:r.radius/Math.max(.38,Math.abs(dot(q.dir,outward)))}
        b.portals.push(portal)
        note(r.rail?'portal':'arcadePass',q.p,q.y+1.9,outward)
        count++
      }
      if(!count)note(r.rail?'portal':'arcadePass',fragments[0].p,fragments[0].y+2)
    }
    start=null
  }
}
function supports(b,routes,note) {
  if(!b.low)return
  const over=routes.find(r=>{
    const q=near(r,b.p)
    return signed(b,q.p)<r.radius&&q.y+r.head<=b.low
  })
  for(const k of [-1,1]) for(const j of [-1,1]) {
    for(const t of [.43,.34,.25,.15]) {
      const p=offset(b,k*b.w*t,j*b.d*(b.o.type==='drum'?.18:.4))
      if(routes.some(r=>{const q=near(r,p);return q.d<r.radius+.9&&q.y<b.low+1.5}))continue
      b.feet.push(p)
      break
    }
  }
  if(over&&b.feet.length<3) {
    const q=near(over,b.p)
    for(const sign of [-1,1])for(const k of [-1,1]){
      const end=Math.abs(dot(b.dir,q.dir))*b.w+Math.abs(dot(b.out,q.dir))*b.d
      const p=offset(q,k*end*.31,sign*(over.radius+1.57))
      if(b.feet.some(v=>distance(p,v)<3.5)||routes.some(r=>{const v=near(r,p);return v.d<r.radius+1&&v.y<b.low+1.5}))continue
      b.feet.push(p)
    }
  }
  if(over)note('transfer',b.p,b.low-.5)
}
function pedestrians(blocks,routes,note) {
  const links=[]
  for(const [i,b] of blocks.entries())for(const c of blocks.slice(i+1)) {
    if(b.o.type==='drum'||c.o.type==='drum'||b.links.length||c.links.length)continue
    const dir=norm(sub(c.p,b.p))
    const axis=t=>Math.abs(dot(dir,t.dir))>.93?t.dir:Math.abs(dot(dir,t.out))>.93?t.out:null
    if(!axis(b)||!axis(c))continue
    const reach=t=>Math.min(t.w/(2*Math.abs(dot(dir,t.dir))),t.d/(2*Math.abs(dot(dir,t.out))))
    const p=add(b.p,mul(dir,reach(b))),q=sub(c.p,mul(dir,reach(c)))
    const len=dot(sub(q,p),dir)
    if(len<6||len>34||Math.abs(b.low-c.low)>10)continue
    const center=mix(p,q,.5)
    if(!routes.some(r=>!r.rail&&near(r,center).d<r.radius))continue
    for(let y=Math.max(b.low,c.low)+8.9;y<Math.min(b.high,c.high)-3;y+=3.5) {
      const box=footprint(center,dir,len,3,y-.7,y+3)
      if(blocks.some(t=>t!==b&&t!==c&&overlaps(t.box,box)))break
      if(routes.some(r=>r.points.some((v,j)=>{const d=sub(v,center),h=r.deck(r.stations[j]);return Math.abs(dot(d,dir))<len/2+r.radius&&Math.abs(dot(d,side(dir)))<r.radius+1.6&&h+r.head>y-.75&&h-1.5<y+3})))continue
      const link={...frame(center,dir),p0:p,p1:q,len,y,owners:[b.o.id,c.o.id]}
      links.push(link)
      b.links.push({...link,door:p});c.links.push({...link,door:q})
      note('spanCity',center,y+1,link.out)
      break
    }
  }
  return links
}
export function resolveLayout(scene) {
  const strokes=scene.filter(o=>o.points&&o.points.some(p=>distance(p,o.points[0])>.05))
  const routes=strokes.filter(o=>o.type!=='junction').map(corridor)
  const blocks=scene.filter(o=>!o.points&&!isPublic(o)).map(structure)
  const events=[],piers=[]
  const note=(rule,p,y,look)=>events.push({rule,p,y,look})
  const relations=resolveCrossings(routes,note)
  const ramps=strokes.filter(o=>o.type==='junction').map(o=>ramp(o,routes,corridor))
  if(ramps.length){
    const base=routes.length
    routes.push(...ramps)
    relations.push(...resolveCrossings(routes,note,base))
    for(const r of ramps)if(!r.problem)connect(r,note,relations)
  }
  for(const b of blocks) {
    for(const r of routes)carve(b,r,note)
    supports(b,routes,note)
  }
  const links=pedestrians(blocks,routes,note)
  for(const r of routes) {
    if(r.rail)note('track',r.points[0],r.deck(0))
    if(!r.rail&&r.y>2)note('viaduct',r.points.at(-1),r.deck(r.length))
    for(let j=1;j<r.stations.length;j++) {
      const s=r.stations[j]
      if(!r.rail&&(r.deck(s)>1)===(r.deck(r.stations[j-1])<=1))note('lift',r.points[j],r.deck(s))
    }
    for(let s=5;s<r.length;s+=12.5) {
      const q=sample(r,s)
      if(q.y<2.1||blocked(r,s,1))continue
      for(const x of [0,-.34,.34]) {
        const p=offset(q,0,x*r.width)
        if(blocks.some(b=>signed(b,p)<1)||routes.some(t=>{const h=near(t,p);return t!==r&&h.d<t.radius+1.1&&h.y<q.y+1}))continue
        piers.push({...q,p,r})
        note('pier',p,q.y/2)
        break
      }
    }
  }
  for(const b of blocks){
    for(const portal of b.portals)relations.push({kind:'portal',from:portal.r.id,to:b.o.id,p:portal.p,y:portal.y})
  }
  for(const l of links)relations.push({kind:'bridge',from:l.owners[0],to:l.owners[1],p:l.p,y:l.y})
  return {routes,strokes:routes,blocks,piers,events,links,relations}
}
export function resolveMetro(scene,layout=resolveLayout(scene),preview){
  const input=new Map(scene.map(o=>[o.id,o]))
  const parks=scene.filter(isPublic)
  const blocks=layout.blocks.map(b=>({...b,o:input.get(b.o.id)}))
  const events=layout.events.slice()
  const note=(rule,p,y,look,source)=>events.push({rule,p,y,look,source})
  const d={...layout,blocks,events,note,parks}
  return Object.assign(d,publicSpaces(d,parks,preview))
}
export function pickMetro(ray,d,plan=false) {
  let hit=null
  function record(o,t) {if(t!=null&&t>0&&(!hit||t<hit.t))hit={o,t}}
  for(const r of d.routes) {
    const edge=(j,k)=>trimSection(r,j)?.(k*r.width/2,.09)??point3(add(r.points[j],joinOffset(r.points,j,k*(r.width/2+.4))),r.deck(r.stations[j])+.09)
    let a=edge(0,-1),b=edge(0,1)
    for(let j=1;j<r.points.length;j++) {
      const c=edge(j,-1),e=edge(j,1)
      record(r.o,triangleHit(ray,a,b,e)??triangleHit(ray,a,e,c))
      a=c;b=e
    }
  }
  if(plan&&hit&&near(d.routes.find(r=>r.o===hit.o),point2(add(ray.origin,mul(ray.dir,hit.t)))).d<1.15)return hit
  for(const b of d.blocks) {
    const diff=sub(point2(ray.origin),b.p),dir=point2(ray.dir)
    let lo=0,hi=Infinity
    for(const [x,v,size] of [[dot(diff,b.dir),dot(dir,b.dir),b.w/2],[dot(diff,b.out),dot(dir,b.out),b.d/2],[ray.origin[1]-(b.low+b.high)/2,ray.dir[1],(b.high-b.low)/2]]){
      const a=(-size-x)/(v||1e-9),c=(size-x)/(v||1e-9)
      lo=Math.max(lo,Math.min(a,c));hi=Math.min(hi,Math.max(a,c))
    }
    if(b.o.type==='drum'){
      const size=dot(dir,dir)
      const center=dot(diff,dir)
      const disc=center*center-size*(dot(diff,diff)-b.w*b.w/4)
      if(disc<0||size<1e-9&&dot(diff,diff)>b.w*b.w/4)continue
      if(size>1e-9){
        lo=Math.max(lo,(-center-Math.sqrt(disc))/size)
        hi=Math.min(hi,(-center+Math.sqrt(disc))/size)
      }
    }
    if(lo>=hi)continue
    const p=add(ray.origin,mul(ray.dir,lo))
    const opening=b.cuts.some(({r,a,z})=>{
      const q=near(r,point2(p))
      return q.s>=a&&q.s<=z&&q.d<r.radius&&p[1]>q.y-1.4&&p[1]<q.y+r.head
    })
    if(!opening)record(b.o,lo)
  }
  if(ray.dir[1]<-.0001){
    const t=(.2-ray.origin[1])/ray.dir[1],p=point2(add(ray.origin,mul(ray.dir,t)))
    for(const zone of d.places)if(zone.source&&zone.cells.some(c=>contains(c,p)))record(zone.source,t)
  }
  return hit
}
