import {extrude,rectangle,sweep} from './primitives.js'
import {InstanceMesh,batchStats} from './instancing.js'
import {widthAt,heightAt} from './profiles.js'
import {wallCrest,wallHeight} from './contacts.js'
import {archTrim,corbel,courses,joints} from './masonry.js'
import {divide} from './layout.js'
import {cables, cargo, cooling, intake, relay} from './utility.js'
import {details, glass, market, pennant, suspension} from './details.js'
import {add, archPoint, atStation, clamp, color, cutArch, cutRect, cutPointed, cutRoof, cutVolume, distance, joinOffset, mix, mul, nearest, norm, point2, point3, random, samples, sub} from './geometry.js'
import {bounds, derive, faceAt, faces, hasRoof, houseLocal, housePoint, inside, isBuilding, isRound, outline, radians, roofFacets, roofHeight, roofSurface, roundSides} from './scene.js'

const c=Object.fromEntries(Object.entries({
  grass:'aeb675', earth:'79684b', edge:'938760', river:'559b96', bank:'b9b57e', path:'d7b889',
  stone:'a7a38a', pale:'dfc7a4', mortar:'8a8775', chimney:'aa735e', iron:'3e5151',
  oak:'72523c', lightOak:'a78658', cutOak:'c2a274', riverStone:'a9aaa1', bark:'74533b',
  leaf:'759651', darkLeaf:'4f784b', lime:'9bad5d', sage:'85a564', glass:'6a9192',
  linen:'ebdbba', ochre:'e6b34e', rose:'be786f', flower:'f5dc93', white:'f7ead3',
  violet:'9668ae', pink:'e991a1', hay:'c2a051', warm:'ffd784', ink:'42382f', waterLeaf:'61934c', aura:'fff0bd'
}).map(([k,v])=>[k,color(v)]))

const houseColors=[
  ['e9cea4','a25b49','684634'],
  ['e7dcc0','687f73','74503c'],
  ['e6c79e','a2784f','6c5544'],
  ['e6cfbd','8d6561','684839'],
  ['c9d6aa','7c7b70','91664b']
].map(a=>a.map(color))

function groundMesh(m,scene,d,preview) {
  const [x,z]=bounds
  m.box([0,-.61,0],[x*2,1.17,z*2],c.earth)
  m.box([0,-.16,0],[x*2+.06,.29,z*2+.06],c.edge)
  m.quad([-x,0,-z],[-x,0,z],[x,0,z],[x,0,-z],c.grass,1)
  for (const t of scene.filter(o=>o.type==='terrain')) {
    m.ghost=t.id===preview
    const ring=(i,r,y)=>[t.x+Math.cos(i*Math.PI/12)*r,y,t.z+Math.sin(i*Math.PI/12)*r/1.16]
    for (let i=0;i<24;i++) {
      const a=ring(i,t.r*.9,t.h),b=ring(i+1,t.r*.9,t.h)
      m.quad(ring(i,t.r,.02),ring(i+1,t.r,.02),b,a,mul(c.earth,.92+random(i)*.17),6)
      m.tri([t.x,t.h,t.z],b,a,c.grass,1)
      if (i%2===0) m.gem(mix(a,b,.5),[.26,.13,.23],c.stone,6)
    }
  }
  for (const r of d.rivers) {
    m.ghost=r.id===preview
    m.ribbon(r.points,r.width+.38,()=>.014,c.bank,5)
    m.ribbon(r.points,r.width,()=>.047,c.river,4)
    for (const {p,dir} of samples(r.points,.47)) {
      const n=[-dir[1],dir[0]]
      for (const sign of [-1,1]) {
        const q=add(p,mul(n,sign*(r.width*.52+.065+random(p[0],p[1])*.17)))
        const k=random(q[0],q[1])
        if (k<.24 && Math.abs(q[0])<x-.1 && Math.abs(q[1])<z-.1) {
          m.gem(point3(q,.08),[.12+k,.07+k*.28,.11+k*.5],mul(c.riverStone,.9+k),6)
        }
      }
    }
  }
  for (const route of d.paths) {
    m.ghost=route.id===preview
    const pts=samples(route.points,.19)
    if (pts.length) pts.push({p:route.points.at(-1),dir:pts.at(-1).dir})
    let portion=[], level=0
    function flush() {
      if (portion.length>1) m.ribbon(portion,route.width,()=>level+.026,c.path,5)
      portion=[]
    }
    for (const {p} of pts) {
      const current=d.ground(p)
      if (Math.abs(current-level)>.05) flush()
      level=current
      if (d.water(p)||d.houses.some(h=>inside(h,p,.02)&&h.y<current+.32)) flush()
      else portion.push(p)
    }
    flush()
    for (const p of route.closed?[]:[route.points[0],route.points.at(-1)]) {
      if (d.water(p)||d.houses.some(h=>inside(h,p))) continue
      const y=d.ground(p)+.027
      const radius=route.width/2
      for (let i=0;i<12;i++) {
        const at=j=>[p[0]+Math.cos(j*Math.PI/6)*radius,y,p[1]+Math.sin(j*Math.PI/6)*radius]
        m.tri(point3(p,y),at(i+1),at(i),c.path,5)
      }
    }
  }
  m.ghost=false
}

function stairs(m,s) {
  const n=Math.max(2,Math.ceil((s.high-s.low)/.18))
  const rotation=Math.atan2(s.dir[1],s.dir[0])+Math.PI/2
  for (let i=0;i<n;i++) {
    const depth=s.travel/n, h=(s.high-s.low)*(1-i/n)
    const q=add(s.p,mul(s.dir,(i+.5)*depth))
    m.box(point3(q,s.low+h*.5),[s.width,h,depth+.025],mul(c.stone,1.04-i*.025),rotation,6)
    const f={p:q,dir:[-s.dir[1],s.dir[0]],out:mul(s.dir,-1)}
    extrude(m,rectangle(f,s.width+.09,depth+.036,.034),s.low+h-.012,.065,c.pale,0,.015)
  }
}

function crossing(m,b) {
  const dir=norm(sub(b.b,b.a)),right=[-dir[1],dir[0]],angle=Math.atan2(dir[1],dir[0])+Math.PI/2
  const length=distance(b.a,b.b)
  const n=Math.max(3,Math.ceil(length/(b.bridge?.24:.57)))
  for (let i=0;i<n;i++) {
    const p=mix(b.a,b.b,(i+.5)/n)
    if (b.bridge) {
      const y=.19+Math.sin((i+.5)/n*Math.PI)*.14
      m.box(point3(p,y),[b.width+.25,.103,length/n+.05],mul(c.cutOak,.88+random(i)*.15),angle)
    } else {
      m.gem(point3(add(p,mul(right,(random(i)-.5)*.29)),.14),[.34,.11,.28],mul(c.riverStone,.93+random(i)*.13),9)
    }
  }
  if (b.bridge) {
    for (const sign of [-1,1]) {
      const off=mul(right,sign*(b.width*.5+.04))
      const line=[]
      for (let i=0;i<5;i++) {
        const p=add(mix(b.a,b.b,i/4),off),y=.21+Math.sin(i/4*Math.PI)*.14
        m.box(point3(p,y+.27),[.105,.64,.11],c.oak,angle)
        const q=point3(p,y+.57)
        line.push(q)
      }
      sweep(m,line,t=>{
        const w=.044+.015*Math.abs(t*2-1)
        return [[-w,-w],[w,-w],[w,w],[-w,w]]
      },c.lightOak)
    }
  }
}

function wallSkin(m,b,d,group) {
  const {points,stations}=b
  for (let i=1;i<points.length;i++) {
    const a=points[i-1],q=points[i],u=stations[i-1],v=stations[i]
    const lowA=d.ground(a),lowB=d.ground(q)
    const highA=lowA+wallHeight(b,u),highB=lowB+wallHeight(b,v)
    const n=joinOffset(points,i-1,widthAt(b,u)/2),k=joinOffset(points,i,widthAt(b,v)/2)
    const frontA=add(a,n),frontB=add(q,k),backA=sub(a,n),backB=sub(q,k)
    const uv=[[u,lowA],[v,lowB],[v,highB],[u,highA]]
    m.quad(point3(frontA,lowA),point3(frontB,lowB),point3(frontB,highB),point3(frontA,highA),c.stone,2,group,uv)
    m.quad(point3(backB,lowB),point3(backA,lowA),point3(backA,highA),point3(backB,highB),c.stone,2,group,[uv[1],uv[0],uv[3],uv[2]])
    m.quad(point3(frontA,highA),point3(frontB,highB),point3(backB,highB),point3(backA,highA),c.stone,0,group,
      [[u,highA],[v,highB],[v,highB],[u,highA]])
    if (!b.closed&&i===1) m.quad(point3(backA,lowA),point3(frontA,lowA),point3(frontA,highA),point3(backA,highA),c.stone,2,group,
      [[u,lowA],[u,lowA],[u,highA],[u,highA]])
    if (!b.closed&&i===points.length-1) m.quad(point3(frontB,lowB),point3(backB,lowB),point3(backB,highB),point3(frontB,highB),c.stone,2,group,
      [[v,lowB],[v,lowB],[v,highB],[v,highB]])
  }
}

function fenceRail(m,a,b,col,thickness) {
  for (const t of [.43,.83]) {
    m.tube(point3(a.p,a.y+t*a.h),point3(b.p,b.y+t*b.h),thickness,thickness,col,4)
  }
  if (Math.min(a.h,b.h)>1.48) m.tube(point3(a.p,a.y+.27),point3(b.p,b.y+.27),thickness,thickness,col,4)
}

function barrierMesh(m,d,b,preview,indices) {
  const gates=d.gaps.filter(g=>g.barrier===b)
  m.ghost=b.id===preview
  if (b.type==='wall') {
    const group=m.group()
    m.clip=m.group()
    for (const h of b.hosts) {
      for (const id of [group,m.clip]) m.excludeBuilding(id,cutVolume,indices.get(h.id))
    }
    for (const g of gates) m.exclude(group,cutArch,g.station,g.arch.base,g.arch.radius,g.arch.spring,g.arch.rise)
    wallSkin(m,b,d,group)
    courses(m,c,d,b,gates)
  } else {
    for (const [start,end] of b.runs) {
      const knots=b.knots.filter(s=>s>start+.06&&s<end-.06)
      const stops=[start]
      for (const s of [...knots,end]) {
        if (s>stops.at(-1)+.01) stops.push(...divide(stops.at(-1),s,.62).slice(1))
      }
      let last
      for (const s of stops) {
        const {p}=atStation(b,s),y=d.ground(p),h=heightAt(b,s)
        if (!(b.closed&&s===b.length)&&!gates.some(g=>Math.abs(g.station-s)<g.width*.51)) {
          m.box(point3(p,y+h*.5),[b.width*.52,h,b.width*.52],c.oak)
        }
        if (last) fenceRail(m,last,{p,y,h},c.lightOak,b.width*.22)
        last={p,y,h}
      }
    }
  }
  for (const g of gates) {
    m.ghost=b.id===preview||g.sources.has(preview)
    if (b.type==='wall') archTrim(m,c,g)
    else {
      for (const sign of [-1,1]) {
        const s=g.station+sign*g.width*.52,{p}=atStation(b,s),h=heightAt(b,s),y=d.ground(p)
        m.box(point3(p,y+h*.5+.1),[.19,h+.2,.19],c.oak)
        m.box(point3(p,y+h+.19),[.24,.1,.24],c.cutOak)
        const swing=norm(add(mul(g.dir,-sign*.14),mul(g.pathDir,-.9)))
        fenceRail(m,{p,y,h},{p:add(p,mul(swing,g.width*.38)),y,h},c.lightOak,b.width*.22)
      }
      const clutter=d.events.find(e=>e.rule==='gateClutter' && e.owner===b.id && distance(e.p,g.p)<g.width+1)
      if (clutter) {
        const p=add(clutter.p,mul(g.pathDir,-.64))
        cart(m,p,d.ground(p),Math.atan2(g.dir[1],g.dir[0]))
      }
    }
  }
  m.clip=0
  m.ghost=false
}

function trim(m,o,wood) {
  const {f,w,y,height,kind}=o
  const front=(u,v,depth)=>{
    const {p,out}=faceAt(f,o.u+u)
    return point3(add(p,mul(out,depth)),v)
  }
  const set=(u,v,depth,[width,height,d],col)=>{
    const count=f.closed?Math.max(1,Math.ceil(width/.29)):1
    for (let i=0;i<count;i++) {
      const t=u+width*((i+.5)/count-.5),{dir}=faceAt(f,o.u+t)
      m.box(front(t,v,depth),[width/count+.006,height,d],col,Math.atan2(dir[1],dir[0]))
    }
  }
  if (kind==='grate') {
    set(0,y+height*.5,.052,[w+.12,height+.12,.082],c.iron)
    set(0,y+height*.5,.107,[w-.02,height-.04,.026],c.ink)
    for (let i=-2;i<=2;i++) set(i*w/6,y+height*.5,.132,[.043,height,.046],c.stone)
    set(0,y+height*.5,.135,[w,.038,.048],c.iron)
    return
  }
  if (kind==='door') {
    const arch=o.arch
    const base=arch.base,spring=arch.base+arch.spring
    const fill=.016
    for (let i=0;i<28;i++) {
      const a=archPoint(arch,i,28),b=archPoint(arch,i+1,28)
      const innerA=front(...a,fill),innerB=front(...b,fill)
      m.quad(front(a[0],base,fill),front(b[0],base,fill),innerB,innerA,
        wood,7,m.clip,[[a[0],base],[b[0],base],b,a])
      const outerA=archPoint(arch,i,28,.116),outerB=archPoint(arch,i+1,28,.116)
      m.quad(front(...a,.085),front(...b,.085),front(...outerB,.085),front(...outerA,.085),c.pale)
      m.quad(innerA,innerB,front(...b,.085),front(...a,.085),mul(c.pale,.77))
    }
    for (const side of [-1,1]) {
      set(side*(arch.radius+.054),(base+spring)*.5,.05,[.12,arch.spring,.16],c.pale)
    }
    for (const t of [.29,.78]) set(0,base+arch.spring*t,.035,[w*.92,.084,.065],mul(wood,.76))
    m.gem(front(w*.27,base+arch.spring*.68,.091),[.041,.045,.034],c.ochre,8)
    return
  }
  const corner=kind==='corner'
  glass(m,c,front,w,y-height*.5,height,o.pointed)
  if (o.shutters) {
    for (const s of [-1,1]) {
      const u=(w*.5+.229)*s
      for (let i=-1;i<=1;i++) set(u+i*.1,y,.083,[.095,height+.035,.07],mul(c.lightOak,.94+.055*i))
      for (const t of [-1,1]) {
        set(u,y+t*height*.34,.125,[.32,.054,.036],wood)
        set(u-s*.127,y+t*height*.34,.149,[.083,.05,.018],c.iron)
      }
    }
  }
  if (o.pointed) return
  for (const sign of [-1,1]) {
    const u=sign*w*.5
    if (!corner || (o.u+u>.06 && o.u+u<f.len-.06)) {
      set(u,y,.036,[.082,height+.13,.11],wood)
    }
    set(0,y+sign*height*.5,.037,[w+.08,.078,.125],wood)
  }
  set(0,y,.011,[w,.044,.066],wood)
  if (!corner) set(0,y-height*.5-.043,.112,[w+.19,.077,.29],c.pale)
}

function emitWall(m,f,y,top,col,material,group,inset=0) {
  for (let i=1;i<f.points.length;i++) {
    const u=f.stations[i-1],v=f.stations[i]
    const a=inset?sub(f.points[i-1],joinOffset(f.points,i-1,inset)):f.points[i-1]
    const b=inset?sub(f.points[i],joinOffset(f.points,i,inset)):f.points[i]
    m.quad(point3(a,y),point3(b,y),point3(b,top),point3(a,top),col,material,group,
      [[u,y],[v,y],[v,top],[u,top]])
  }
}

function buildingMesh(m,d,h,indices,preview) {
  const [plaster,roof,wood]=houseColors[h.palette%houseColors.length]
  const y=h.y,top=y+h.h,peak=top+h.pitch
  const u=-h.w/2,v=h.w/2,a=-h.d/2,b=h.d/2
  const surface=roofSurface(h),angle=radians(h.rotation??0),pointed=h.type==='tower'
  const masonry=h.masonry||pointed&&(!h.timber||isRound(h))
  const openings=d.openings.filter(o=>o.h===h)
  const own=indices.get(h.id)
  const neighbors=d.joins.flatMap(join=>join.a===h?[join.b]:join.b===h?[join.a]:[])
  const trimWalls=m.group(own,true)
  for (const other of neighbors) m.excludeBuilding(trimWalls,cutVolume,indices.get(other.id))
  m.ghost=h.id===preview
  m.clip=trimWalls
  for (const f of faces(h)) {
    const group=m.group(own,true),mat=masonry?mul(c.pale,1.03):f.side%2?mul(plaster,.96):plaster
    const wallOpenings=openings.filter(o=>o.side===f.side)
    for (const other of neighbors) m.excludeBuilding(group,cutVolume,indices.get(other.id))
    for (const o of wallOpenings) {
      const offsets=f.closed&&o.u-o.w*.5<0?[0,f.len]:f.closed&&o.u+o.w*.5>f.len?[0,-f.len]:[0]
      for (const shift of offsets) {
        if (o.arch) m.exclude(group,cutArch,o.u+shift,o.arch.base,o.arch.radius,o.arch.spring,o.arch.rise)
        else if (o.pointed) {
          const rise=Math.min(o.height*.42,o.w*.67)
          m.exclude(group,cutPointed,o.u+shift,o.y-o.height*.5,o.w*.5,o.height-rise,rise)
        }
        else if (o.kind==='grate') m.exclude(group,cutRect,o.u+shift,o.y+o.height*.5,o.w*.5,o.height*.5)
        else m.exclude(group,cutRect,o.u+shift,o.y,o.w*.5,o.height*.5)
      }
    }
    const direction=Math.atan2(f.dir[1],f.dir[0])
    emitWall(m,f,y,top,mat,masonry?2:6,group)
    if (!hasRoof(h)) emitWall(m,f,y+.04,top,mul(mat,.83),masonry?2:6,group,.19)
    if (!hasRoof(h)) {
      for (let i=0;i<f.points.length-1;i++) {
        const a=f.points[i],b=f.points[i+1]
        const trimY=top-.08
        m.tube(point3(a,trimY),point3(b,trimY),.092,.092,c.pale,5,trimWalls)
      }
    }
    if (hasRoof(h)&&!pointed&&f.side%2) {
      const middle=mix(f.a,f.b,.5)
      m.tri(point3(f.a,top),point3(f.b,top),point3(middle,peak),mat,masonry?2:6,group,[[0,top],[f.len,top],[f.len*.5,peak]])
      if (!masonry&&!wallOpenings.some(o=>o.attic)) m.box(point3(middle,top+h.pitch*.45-.1),[.094,h.pitch*.9+.2,.1],wood,direction)
      for (const end of [f.a,f.b]) m.tube(point3(end,top-.15),point3(middle,peak-.15),.084,.084,wood,4)
    }
  }
  if (!isRound(h)) for (const [x,z] of [[u,a],[u,b],[v,a],[v,b]]) {
    const p=housePoint(h,[x,z])
    const wrapped=openings.some(o=>o.kind==='corner'&&distance(o.p,p)<.39)
    if (!wrapped) m.box(point3(p,y+(h.h-.11)*.5),[.136,h.h-.11,.136],masonry?c.pale:wood,angle)
  }
  if (hasRoof(h)) pitchedRoof(m,d,h,indices,surface,neighbors,roof,wood)
  else openTop(m,h,pointed?c.pale:plaster,wood)
  for (const base of d.corbels) if (base.h===h) corbel(m,c,base)
  details(m,c,d,h,wood,roof,preview)
  for (const o of openings) {
    m.ghost=h.id===preview||o.sources.includes(preview)
    trim(m,o,wood)
  }
  m.clip=0
  m.ghost=false
}

function pitchedRoof(m,d,h,indices,surface,neighbors,roof,wood) {
  const own=indices.get(h.id),roofGroup=m.group(own),trimGroup=m.group(own,true)
  for (const other of neighbors) {
    m.excludeBuilding(roofGroup,cutRoof,indices.get(other.id))
    m.excludeBuilding(trimGroup,cutRoof,indices.get(other.id))
  }
  for (const ch of d.chimneys.filter(ch=>ch.h===h)) m.exclude(roofGroup,cutRect,...ch.local,ch.w*.48,ch.w*.48)
  for (const o of d.dormers.filter(o=>o.h===h)) {
    m.excludeOriented(roofGroup,o.local,o.width*.48,o.depth*.485,o.tangent)
  }
  const facets=roofFacets(h),peak=surface.ridge
  const uv=facet=>facet.map(p=>houseLocal(h,point2(p)))
  if (h.type==='house') {
    for (const coords of facets) {
      m.quad(...coords,roof,3,roofGroup,uv(coords))
      m.tube(coords[0],coords[1],.09,.09,mul(wood,.93),6,trimGroup)
      m.tube(coords[0],coords[3],.082,.082,wood,6,trimGroup)
      m.tube(coords[1],coords[2],.082,.082,wood,6,trimGroup)
    }
    m.tube(facets[0][2],facets[0][3],.10,.10,mul(roof,1.08),9,trimGroup)
    return
  }
  for (const [i,facet] of facets.entries()) {
    const [a,b,apex,d]=facet
    if (d) m.quad(a,b,apex,d,roof,8,roofGroup,uv(facet))
    else m.tri(a,b,apex,roof,8,roofGroup,uv(facet))
    if (i<(isRound(h)?roundSides:4)) m.tube(a,b,.085,.085,wood,6,trimGroup)
    if (!isRound(h)) m.tube(b,apex,.04,.04,mul(roof,.95),6,trimGroup)
  }
  const old=m.clip
  m.clip=trimGroup
  m.gem([h.x,peak+.01,h.z],[.142,.18,.142],c.ochre,9)
  m.tube([h.x,peak+.06,h.z],[h.x,peak+.33,h.z],.081,0,c.oak,7)
  if (surface.gallery||h.h>=4.65) {
    const mast=[h.x,peak+.95,h.z]
    m.tube([h.x,peak+.18,h.z],mast,.026,.026,c.oak,6)
    m.gem(mast,[.05,.075,.05],c.ochre,6)
    const point=(u,v)=>add(mast,[u,-.06-v+.06*Math.sin(u*7),Math.sin(u*5)*.11])
    for (let i=0;i<8;i++) {
      const u=i*.125,v=u+.125
      m.quad(point(u,0),point(v,0),point(v,.43*(1-v)),point(u,.43*(1-u)),h.id%2?c.rose:c.glass)
    }
  }
  m.clip=old
}

function openTop(m,h,wall,wood) {
  const y=h.y+h.h
  const outdoor=outline(h,h.w/2,h.d/2)
  const indoor=outline(h,h.w/2-.19,h.d/2-.19)
  const deck=y-Math.min(.38,h.h*.8)
  for (let i=0;i<outdoor.length;i++) {
    const j=(i+1)%outdoor.length
    m.quad(point3(outdoor[j],y),point3(outdoor[i],y),point3(indoor[i],y),point3(indoor[j],y),wall)
    m.tri([h.x,deck,h.z],point3(indoor[j],deck),point3(indoor[i],deck),mul(wood,1.38),5)
    if (h.type!=='tower') continue
    const a=outdoor[i],b=outdoor[j],width=distance(a,b),dir=norm(sub(b,a))
    const pieces=isRound(h)?1:Math.max(3,Math.round(width/.66))
    for (let k=0;k<pieces;k++) {
      if (isRound(h)&&i%2) continue
      const p=add(mix(a,b,(k+.5)/pieces),mul([dir[1],-dir[0]],-.14))
      m.box(point3(p,y+.153),[width/pieces*.67,.306,.31],mul(wall,.94+random(i,k)*.11),Math.atan2(dir[1],dir[0]),6)
    }
  }
}

function supportMesh(m,{h,posts}) {
  const angle=radians(h.rotation??0)
  for (const {p,low} of posts) {
    const top=h.y
    m.box(point3(p,(top+low)*.5),[.21,top-low,.21],c.oak,angle)
    m.box(point3(p,low+.065),[.34,.14,.34],c.stone,angle,6)
    const q=mix(p,[h.x,h.z],.42)
    m.tube(point3(p,Math.max(low,top-.63)),point3(q,top-.07),.074,.074,c.oak,4)
  }
  const ring=outline(h,h.w*.5,h.d*.5)
  for (let i=0;i<ring.length;i++) {
    const a=ring[i],b=ring[(i+1)%ring.length]
    m.tri([h.x,h.y,h.z],point3(a,h.y),point3(b,h.y),c.oak)
    m.tube(point3(a,h.y-.06),point3(b,h.y-.06),.095,.095,c.oak,5)
  }
}

function chimneyMesh(m,o) {
  const {h,w,local}=o,angle=radians(h.rotation??0)
  const [x,z]=local
  const l=x-w/2,r=x+w/2,a=z-w/2,b=z+w/2
  const low=o.base??Math.min(...[[l,a],[r,a],[l,b],[r,b]].map(p=>roofHeight(h,housePoint(h,p))))-.13
  const high=roofHeight(h,housePoint(h,[clamp(0,l,r),clamp(0,a,b)]))+o.height
  if (o.base!=null) {
    const n=Math.ceil((high-low)/.32)
    for (let i=0;i<n;i++) {
      const size=w+random(i,o.id)*.045
      m.box(point3(o.p,low+(high-low)*(i+.5)/n),[size,(high-low)/n-.009,size],mul(c.stone,1+random(i,4)*.23),angle,6)
    }
  } else m.box(point3(o.p,(low+high)*.5),[w,high-low,w],c.chimney,angle,6)
  m.box(point3(o.p,high),[w+.14,.15,w+.14],c.pale,angle)
  m.box(point3(o.p,high+.078),[w*.53,.013,w*.53],c.iron,angle)
}

function nestMesh(m,o) {
  const {p,y}=o
  m.gem(point3(p,y),[.34,.11,.30],c.bark,10)
  for (let i=0;i<18;i++) {
    const a=i*2.399
    const q=add(p,[Math.cos(a)*.23,Math.sin(a)*.23])
    m.tube(point3(q,y+.09),point3(add(q,[Math.sin(a)*.24,-Math.cos(a)*.22]),y+.10+random(i)*.09),.019,.012,mul(c.lightOak,.8+random(i)*.32),4)
  }
  for (let i=0;i<3;i++) m.gem(point3(add(p,[(i-1)*.1,(i%2)*.08]),y+.105),[.059,.095,.058],c.white,7)
}

function pot(m,p,y,seed) {
  m.tube(point3(p,y+.045),point3(p,y+.29),.121,.17,c.chimney,10)
  m.tube(point3(p,y+.258),point3(p,y+.305),.181,.181,c.rose,9)
  for (let i=0;i<5;i++) {
    const a=i*2.4
    m.gem(point3(add(p,[Math.sin(a)*.13,Math.cos(a)*.13]),y+.33+random(i,seed)*.17),[.115,.13,.105],i%2?c.leaf:c.lime,6)
  }
}

function lantern(m,o) {
  const {p,y,attach}=o
  if (attach) {
    m.tube(point3(attach.p,y+.23),point3(p,y+.23),.033,.033,c.iron,5)
    m.tube(point3(p,y+.23),point3(p,y+.11),.029,.029,c.iron,5)
  } else {
    m.box(point3(p,y*.49),[.063,y,.063],c.oak)
  }
  m.box(point3(p,y),[.177,.23,.177],c.warm)
  m.box(point3(p,y-.135),[.226,.064,.226],c.iron)
  m.tube(point3(p,y+.092),point3(p,y+.211),.169,0,c.iron,4)
  for (const x of [-.075,.075]) for (const z of [-.075,.075]) {
    m.box(point3(add(p,[x,z]),y),[.027,.26,.027],c.iron)
  }
}

function ivy(m,o) {
  const {p,attach}=o, host=attach.host
  const tangent=[attach.out[1],-attach.out[0]]
  const center=i=>add(p,mul(tangent,Math.sin(i*.61)*.11))
  const count=Math.min(22,Math.floor(((host.h??2.42)-.16)/.108))
  for (let i=1;i<count;i++) {
    const y=o.y+i*.107
    m.tube(point3(center(i-1),y-.105),point3(center(i),y),.023,.019,c.darkLeaf,4)
    for (let k=0;k<3;k++) {
      const q=add(add(center(i),mul(tangent,(random(i,k)-.5)*.32)),mul(attach.out,random(k,i)*.085))
      m.gem(point3(q,y+random(i,k)*.10),[.13,.13,.11],[c.darkLeaf,c.leaf,c.lime][(k+i)%3],5)
    }
  }
}

function flowers(m,o) {
  for (let i=0;i<12;i++) {
    const angle=i*2.4,r=Math.sqrt(i/12)*.72
    const p=add(o.p,[Math.sin(angle)*r,Math.cos(angle)*r])
    const h=.17+random(i,o.id)*.28
    m.tube(point3(p,o.y),point3(p,o.y+h),.014,.012,c.darkLeaf,4)
    m.gem(point3(p,o.y+h),[.07,.055,.075],[c.flower,c.white,c.rose][i%3],6)
  }
}

function flowerSite(m,o) {
  const height=.23+random(o.seed)*.42
  const q=add(o.p,[(random(o.seed,2)-.5)*.095,(random(o.seed,4)-.5)*.095])
  m.tube(point3(o.p,o.y),point3(q,o.y+height),.013,.01,c.darkLeaf,4)
  for (let i=0;i<6;i++) {
    const a=i*2.4,dir=[Math.cos(a),Math.sin(a)]
    const v=add(o.p,mul(dir,.12+random(o.seed,i)*.092))
    const leaf=point3(v,o.y+.18+random(i,o.seed)*.22)
    const off=mul([-dir[1],dir[0]],.076)
    m.tri(point3(add(o.p,off),o.y+.04),point3(sub(o.p,off),o.y+.04),leaf,i%2?c.darkLeaf:c.leaf)
  }
  if (height>.5) {
    for (let i=0;i<5;i++) {
      const r=.115-i*.013
      m.gem(point3(q,o.y+height-.19+i*.087),[r,.111,r],i%2?c.violet:mul(c.violet,1.2),5)
    }
  } else {
    m.gem(point3(q,o.y+height+.05),[.105,.078,.105],[c.flower,c.white,c.pink][Math.floor(random(o.seed,3)*3)],7)
  }
}

function lilySite(m,o) {
  const chance=random(o.seed,31)
  const size=.112+random(o.seed,7)*.078, angle=random(o.seed,2)*Math.PI*2
  const y=o.y+chance*.009
  for (let k=0;k<9;k++) {
    const rim=j=>[o.p[0]+Math.cos(angle+j*.63)*size,y,o.p[1]+Math.sin(angle+j*.63)*size]
    m.tri(point3(o.p,y),rim(k+1),rim(k),mul(c.waterLeaf,.95+chance*.13))
  }
  if (chance>.76) {
    for (let i=0;i<7;i++) {
      const v=add(o.p,[Math.sin(i*.898)*.062,Math.cos(i*.898)*.062])
      m.gem(point3(v,y+.064),[.048,.085,.048],chance>.9?c.white:c.pink,4)
    }
    m.gem(point3(o.p,y+.104),[.041,.043,.041],c.ochre,5)
  }
}

function cart(m,p,y,angle) {
  const dir=[Math.cos(angle),Math.sin(angle)], side=[-dir[1],dir[0]]
  m.box(point3(p,y+.40),[.88,.34,.48],c.lightOak,angle)
  m.box(point3(p,y+.58),[.75,.23,.43],c.hay,angle,6)
  for (const s of [-1,1]) {
    const a=add(p,mul(side,s*.31)),b=add(p,mul(side,s*.39))
    m.tube(point3(a,y+.267),point3(b,y+.267),.23,.23,c.oak,12)
    m.tube(point3(b,y+.267),point3(add(b,mul(side,s*.026)),y+.267),.074,.074,c.cutOak,8)
    const handle=add(add(p,mul(dir,.39)),mul(side,s*.18))
    m.tube(point3(handle,y+.32),point3(add(handle,mul(dir,.69)),y+.23),.034,.034,c.oak,5)
  }
  const bale=add(p,mul(dir,-.78))
  m.box(point3(bale,y+.16),[.54,.33,.38],c.hay,angle+.3,6)
}

function planter(m,c,o) {
  const angle=Math.atan2(o.o.f.dir[1],o.o.f.dir[0])
  const w=o.o.w*.82
  m.box(point3(o.p,o.y),[w,.18,.24],c.oak,angle)
  for (let i=0;i<Math.max(4,Math.ceil(w/.18));i++) {
    const q=add(o.p,mul(o.o.f.dir,(random(i,2)-.5)*w))
    m.gem(point3(q,o.y+.18+random(i)*.10),[.117,.10,.12],i%2?c.leaf:c.darkLeaf,7)
    if (i%2) m.gem(point3(q,o.y+.29+random(i)*.10),[.066,.075,.064],i%3?c.rose:c.white,7)
  }
}

const kits={
  village:{box:planter,market,dormer:glass,banner:pennant,link:suspension},
  utility:{box:cooling,market:cargo,dormer:intake,banner:relay,link:cables}
}

function decorationMesh(m,o) {
  if (o.type==='box'||o.type==='market') {
    m.kit[o.type](m,c,o)
  } else if (o.type==='doorProps') {
    pot(m,add(o.p,mul(o.frame.dir,-.18)),o.y,o.o.u)
    const q=add(o.p,mul(o.frame.dir,.18))
    m.tube(point3(q,o.y+.02),point3(q,o.y+.38),.18,.16,c.lightOak,10)
    for (const y of [.08,.29]) m.tube(point3(q,o.y+y),point3(q,o.y+y+.044),.184,.179,c.iron,10)
  } else if (o.type==='lantern') lantern(m,o)
  else if (o.type==='ivy') ivy(m,o)
  else if (o.type==='lilySite') lilySite(m,o)
  else if (o.type==='flowerSite') flowerSite(m,o)
  else flowers(m,o)
}

function greenery(m,d,rich) {
  const clear=(p,pad)=>!d.water(p)&&!d.houses.some(h=>inside(h,p,pad))&&
    !d.paths.some(s=>nearest(p,s.points).d<s.width*.5+pad)&&
    !d.barriers.some(s=>nearest(p,s.points).d<pad+s.width*.5)
  const trees=[[-18,-10],[-16,-11.4],[-11.7,-12.7],[-2.7,-14],[4.8,-12.2],[8.1,-13.7],[14.8,-12.5],
    [18,-9.5],[19.1,-6.8],[20,-.5],[-20,1],[-19.3,11.1],[-12,12.9],[5.4,13],[9.5,12.2],[18.3,13.4]]
  for (let i=0;i<20;i++) trees.push([-19.8+i*2.08,-11.6+random(i,6)*3.76])
  const foliage=[c.leaf,c.sage,c.lime,c.darkLeaf]
  if (rich) for (const [i,p] of trees.entries()) {
    if (!clear(p,1.53)) continue
    const y=d.ground(p),h=1.72+random(i,3)*1.46+(p[1]<-7?.78:0)
    m.tube(point3(p,y),point3(p,y+h),.17,.06,c.bark,7)
    for (let j=0;j<7;j++) {
      const a=j*2.4,r=j===0?0:.54+random(i,j)*.53
      const q=add(p,[Math.cos(a)*r,Math.sin(a)*r])
      const cy=y+h+(j===0?.53:random(i,j)*.52-.14),scale=.72+random(j,i)*.45
      if (j) m.tube(point3(p,y+h*.62),point3(q,cy),.056,.033,c.bark,5)
      const tint=foliage[i%4]
      const at=(k,r,v)=>[q[0]+Math.cos(k*Math.PI/4)*scale*r,cy+v*scale,q[1]+Math.sin(k*Math.PI/4)*scale*r]
      for (let k=0;k<8;k++) {
        const col=mul(tint,.9+random(j,k)*.18)
        m.tri(at(k,.79,.59),at(k+1,.79,.59),at(k,0,1.11),mul(col,1.14))
        m.quad(at(k,.79,.59),at(k+1,.79,.59),at(k+1,.92,-.31),at(k,.92,-.31),col)
        m.tri(at(k,.92,-.31),at(k+1,.92,-.31),at(k,0,-.92),mul(col,.84))
      }
    }
  }
  const grassCount=rich?850:190
  for (let i=0;i<grassCount*4;i++) {
    const [x,z]=i<grassCount?[21.6,15.55]:[bounds[0]-.4,bounds[1]-.45]
    const p=[(random(i,11)*2-1)*x,(random(i,19)*2-1)*z]
    if (i>=grassCount&&Math.abs(p[0])<=21.6&&Math.abs(p[1])<=15.55) continue
    const s=random(i,7)
    if (!clear(p,.14)) continue
    const y=d.ground(p)
    if (s<.05 && rich) {
      m.gem(point3(p,y+.17),[.29+s,.17,.31],c.sage,7)
    } else {
      for (let j=0;j<3;j++) {
        const q=add(p,[(j-1)*.052,Math.sin(j)*.07])
        m.tri(point3(add(q,[-.038,0]),y+.005),point3(add(q,[.036,0]),y+.005),
          point3(add(q,[(random(j,i)-.5)*.13,.07]),y+.09+s*.13),s<.45?c.sage:c.lime)
      }
    }
  }
}

function selection(m,o,d) {
  const line=(a,b,y)=>m.tube(point3(a,y),point3(b,y),.032,.032,c.aura,6)
  if (o.type==='house') {
    for (const f of faces(o)) {
      const a=add(f.a,mul(f.out,.075)),b=add(f.b,mul(f.out,.075)), margin=.36
      line(a,mix(a,b,margin/f.len),Math.max(o.y,d.ground(a))+.035)
      line(b,mix(b,a,margin/f.len),Math.max(o.y,d.ground(b))+.035)
    }
  } else if (o.points) {
    const point=i=>{
      const p=o.points[i],s=o.stations[i]
      const h=o.type==='wall'?wallCrest(o,s)+.03:o.type==='fence'?heightAt(o,s)+.11:.13
      return point3(p,d.ground(p)+h)
    }
    for (let i=1;i<o.points.length;i++) m.tube(point(i-1),point(i),.032,.032,c.aura,6)
  }
}

function architecture(m,d,preview) {
  for (const o of d.crossings) {
    m.ghost=o.owner===preview
    crossing(m,o)
  }
  for (const o of d.steps) {
    m.ghost=o.owner===preview
    stairs(m,o)
  }
  const indices=new Map(d.houses.map(o=>[o.id,m.building(roofSurface(o),o)]))
  d.barriers.forEach(o=>barrierMesh(m,d,o,preview,indices))
  joints(m,c,d,preview)
  for (const o of d.landings) {
    m.ghost=o.h.id===preview
    supportMesh(m,o)
  }
  d.houses.forEach(o=>buildingMesh(m,d,o,indices,preview))
  for (const o of d.chimneys) {
    m.ghost=o.id===preview
    chimneyMesh(m,o)
  }
  for (const o of d.nests) {
    m.ghost=o.house===preview
    nestMesh(m,o)
  }
  m.ghost=false
  d.links.forEach(o=>m.kit.link(m,c,o))
}

function fittings(m,d,preview){
  for (const o of d.decorations) {
    m.ghost=o.id===preview||o.o?.sources.includes(preview)
    decorationMesh(m,o)
  }
}

export function villageBuilder(){
  const cache=new Map()
  let signature,d
  return function build(scene,{rich=true,selected=0,preview=0,kit='village'}={}){
    const start=performance.now(),key=JSON.stringify(scene)
    if(key!==signature){
      d=derive(scene)
      signature=key
    }
    const rebuilt=[],batches=[]
    function part(name,input,emit,base=false){
      const state=JSON.stringify(input)
      let slot=cache.get(name)
      if(slot?.state!==state){
        const m=new InstanceMesh()
        m.kit=kits[kit]
        emit(m)
        const batch={...m.finish(!base),key:name}
        slot={state,batch,mesh:base||name==='architecture'?m.buffers():null}
        if(name==='architecture')delete slot.mesh.vertices
        cache.set(name,slot)
        rebuilt.push(name)
      }
      batches.push(slot.batch)
      return slot.mesh
    }
    const land=scene.filter(o=>['path','river','terrain'].includes(o.type)||isBuilding(o))
    const ground=part('ground',[land,land.some(o=>o.id===preview)?preview:0],m=>groundMesh(m,scene,d,preview),true)
    const solids=scene.filter(o=>o.type!=='flower')
    const cuts=part('architecture',[solids,kit,solids.some(o=>o.id===preview)?preview:0],m=>architecture(m,d,preview))
    part('fittings',[key,kit,preview],m=>fittings(m,d,preview))
    part('vegetation',[land,d.barriers.map(b=>[b.points,b.width]),rich],m=>greenery(m,d,rich))
    const picked=d.strokes.find(o=>o.id===selected)??scene.find(o=>o.id===selected)
    part('selection',[selected,selected?key:null],m=>{if(picked)selection(m,picked,d)})
    const stats=batchStats(batches,rebuilt,start,ground.vertices.byteLength)
    return {...ground,...cuts,batches,stats,events:d.events,derived:d}
  }
}
export const buildScene=villageBuilder()
