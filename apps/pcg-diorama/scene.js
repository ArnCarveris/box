import {profile,widthAt} from './profiles.js'
import {contactRules,contacts,resolveGaps,wallHeight} from './contacts.js'
import {add, archProfile, clamp, closest, distance, dot, intersection, mix, mul, nearest, norm, random, samples, spline, sub} from './geometry.js'
import {faceAt, faceDistance, faces, floorHeight, floors, hasRoof, houseLocal, housePoint, inside, isBuilding, roofHeight, roofOverlap, roofContours} from './surfaces.js'
import {architecture, architectureRules, fitDecoration} from './architecture.js'
export * from './surfaces.js'

export {architectureRules}

export const bounds=[44,32]
export const rules={
  ...contactRules,
  ...architectureRules,
  doorway:['Doorway','Path meets house'],
  arch:['Archway','Path crosses wall'],
  gate:['Fence gate','Path crosses fence'],
  crossing:['Water crossing','Path crosses water'],
  terrainSteps:['Terrain stairs','Path climbs a bank'],
  entranceSteps:['Entrance stairs','Path reaches raised house'],
  drain:['Drainage grate','Path reaches flooded house'],
  archWidth:['Width-matched arch','Opening follows path width'],
  merged:['Merged window','Adjacent windows share one opening'],
  laundry:['Clothesline','Windows face each other'],
  lowWindow:['Window becomes door','Window meets ground'],
  cornerWindow:['Corner window','Window reaches a corner'],
  nest:['Bird’s nest','Roofs meet'],
  chimney:['Chimney fit','Chimney meets another roof'],
  supports:['Supports','Raised house meets grade'],
  wallLantern:['Wall lantern','Lantern snaps to wall'],
  ivy:['Climbing ivy','Decor meets wall'],
  lilies:['Lily pads','Flowers meet water'],
  doorClutter:['Doorstep props','Door has clear space beside it'],
  windowClutter:['Window box','Window has sill space'],
  gateClutter:['Gate props','Gate has clear roadside space']
}

export const toolNames={
  select:'Select',house:'House',tower:'Tower',path:'Path',wall:'Wall',fence:'Fence',river:'River',terrain:'Terrain',
  door:'Door',window:'Window',chimney:'Chimney',lantern:'Lantern',decor:'Ivy',flower:'Flowers',erase:'Erase'
}

const strokes=(id,type,width,points)=>({id,type,width,points})
const house=(id,x,z,w,d,y,h,palette)=>({id,type:'house',x,z,w,d,y,h,pitch:1.45,palette})
const anchor=(id,type,host,side,u,y)=>({id,type,host,side,u,y})

const dormer=(id,host,x,z)=>({id,type:'window',host,roofUV:[x,z]})

export function sampleScene() {
  return [
    strokes(1,'river',3.25,[[-22,5.8],[-15,4.4],[-8,3.9],[-2,4.8],[5,5.5],[12,4.1],[22,2.8]]),
    strokes(2,'river',1.45,[[11,4.2],[12.6,8],[15.5,12],[16.1,16]]),
    strokes(3,'path',1.27,[[-6,15.8],[-5,11.5],[-5.8,7.2],[-7.2,3.8],[-7.5,.1],[-7.4,-2.7],[-7.4,-6.1]]),
    strokes(4,'path',1.09,[[-7.4,-1.25],[-2.7,-.4],[3.2,-.4],[8.1,.15],[10.4,-.7],[11.55,-3.8]]),
    strokes(5,'path',.95,[[7,14],[10.7,11.5],[14.8,10.4],[18.2,9.9],[21,8.1]]),
    strokes(6,'wall',.44,[[-17.8,-2.3],[-13.4,-1.55],[-7.3,-1.52],[-2.4,-1.48]]),
    strokes(7,'fence',.25,[[1.1,2.4],[3.8,1.4],[6.9,-.15],[8.15,-2.6],[7.6,-4.2]]),
    {...house(8,-7.3,-8.05,5.3,4.1,0,3.42,0),pitch:2.18},
    {...house(9,-3.48,-9.16,3.3,3.6,0,4.43,1),pitch:1.85,bays:true},
    {...house(10,2.12,-7.2,4.4,4.4,0,4.81,2),pitch:2,bays:true},
    house(11,11.6,-5.5,4.5,3.8,1.15,2.85,1),
    house(12,-15.05,4.18,3.9,3.3,-.7,2.6,2),
    strokes(13,'path',.92,[[-17.5,10],[-15.4,8.5],[-15,6.1],[-15,4.9]]),
    {id:14,type:'terrain',x:18.8,z:9.3,r:3.45,h:1.12},
    anchor(15,'window',8,0,.114,1.92),
    anchor(16,'window',8,0,.265,1.94),
    anchor(17,'window',8,0,.93,1.8),
    anchor(18,'window',9,1,.22,1.9),
    anchor(19,'window',10,3,.36,1.93),
    anchor(20,'window',10,0,.64,.43),
    anchor(21,'window',11,0,.77,.75),
    anchor(22,'chimney',8,0,.94,0),
    anchor(23,'door',10,0,.26,0),
    {id:24,type:'lantern',x:-10.3,z:-1.38},
    {id:25,type:'decor',x:-14.2,z:-1.45},
    {id:26,type:'decor',x:4.1,z:-5.1},
    {id:27,type:'flower',x:4.5,z:5.75},
    {id:28,type:'flower',x:17.8,z:3.1},
    {id:29,type:'flower',x:-10.7,z:9.1},
    {id:30,type:'flower',x:1.3,z:10.2},
    {id:31,type:'lantern',x:8.2,z:2.35},
    {id:32,type:'tower',shape:'round',x:-9.71,z:-9.55,w:3.3,d:3.3,y:0,h:5.14,pitch:3.2,palette:0,bays:true},
    {id:33,type:'tower',shape:'square',x:13.74,z:-6.84,w:2.92,d:2.92,y:0,h:4.35,pitch:2.33,palette:1,gallery:true,rotation:-9},
    {id:34,type:'tower',shape:'square',x:-14.45,z:-8.31,w:3.1,d:3.1,y:0,h:3.89,pitch:2.24,palette:2,roof:false,rotation:14},
    anchor(35,'window',32,0,.87,2.38),
    anchor(36,'window',33,0,.54,2.65),
    anchor(37,'window',34,0,.53,2.02),
    dormer(38,8,.37,.68),dormer(39,32,.13,.56),
    anchor(40,'door',10,0,.45,3.4),
    {...house(41,11.08,-5.45,1.8,1.8,5.56,.38,1),type:'tower',shape:'square',gallery:true,pitch:1.45},
    anchor(42,'window',9,1,.39,3.38),anchor(43,'window',10,3,.21,3.45),
    {...house(44,-5.64,-5.92,1.88,1.88,2.22,2.14,0),type:'tower',shape:'round'},
    anchor(45,'window',44,0,0,1.14),
    {...strokes(46,'wall',.92,[[18,-7],[17.4,-2],[17.7,3.1],[18.3,7.2]]),h:3.12},
    {...strokes(47,'wall',.42,[[4,-6],[5.54,-4],[7.9,-2.3],[10,-1.72]]),h:.85}
  ]
}

export function resolveStroke(o) {
  return profile(o,{...o,...spline(o.points,o.closed,o.lines)})
}

export const strokeKinds=['path','wall','fence','river']

export function terrainAt(scene,p) {
  let height=0
  for (const h of scene) {
    if (h.type==='terrain' && Math.hypot(p[0]-h.x,(p[1]-h.z)*1.16)<h.r*.9) height=Math.max(height,h.h)
  }
  return height
}

export function riverAt(rivers,p) {
  let result=null
  for (const river of rivers) {
    const q=nearest(p,river.points)
    if (q.d<river.width/2 && (!result || q.d<result.d)) result={river,...q}
  }
  return result
}

export function attachment(scene,p,range=1.3) {
  let result=null
  const see=(host,side,a,b)=>{
    const q=closest(p,a,b)
    if (q.d>=range || (result && q.d>=result.d)) return
    result={host,side,u:q.t,...q,out:norm([-b[1]+a[1],b[0]-a[0]])}
    if (host.type==='wall') {
      result.station=host.stations[side]+q.t*(host.stations[side+1]-host.stations[side])
      if (dot(result.out,sub(p,q.p))<0) result.out=mul(result.out,-1)
    }
  }
  for (const h of scene) {
    if (isBuilding(h)) {
      for (const f of faces(h)) {
        for (let i=1;i<f.points.length;i++) see(h,f.side,f.points[i-1],f.points[i])
      }
    }
    if (h.type==='wall') {
      for (let i=1;i<h.points.length;i++) see(h,i-1,h.points[i-1],h.points[i])
    }
  }
  return result
}

const patchSpacing=.46
const seedSpacing=.23
export function flowerCenter(p) {
  return p.map(x=>Math.round(x/patchSpacing)*patchSpacing)
}

export function flowerSites(patches) {
  const covered=new Map()
  for (const patch of patches) {
    const [cx,cz]=flowerCenter([patch.x,patch.z])
    const radius=patch.radius??.73
    for (let x=Math.floor((cx-radius)/seedSpacing);x<=Math.ceil((cx+radius)/seedSpacing);x++) {
      for (let z=Math.floor((cz-radius)/seedSpacing);z<=Math.ceil((cz+radius)/seedSpacing);z++) {
        const id=`${x},${z}`
        if (covered.has(id)) continue
        const p=[(x+.18+random(x,z)*.64)*seedSpacing,(z+.18+random(z,x+13)*.64)*seedSpacing]
        if (distance(p,[cx,cz])<=radius) covered.set(id,{p,seed:random(x+47,z-13)*107,owner:patch.id})
      }
    }
  }
  return covered
}

export function derive(scene) {
  const houses=scene.filter(isBuilding)
  const strokes=scene.filter(o=>strokeKinds.includes(o.type)).map(resolveStroke).filter(o=>o.length>0)
  const paths=strokes.filter(o=>o.type==='path'),rivers=strokes.filter(o=>o.type==='river')
  const barriers=strokes.filter(o=>o.type==='wall'||o.type==='fence')
  const events=[], openings=[], gaps=[], crossings=[], steps=[], supports=[], joins=[], nests=[], chimneys=[], decorations=[]
  const ground=p=>terrainAt(scene,p)
  const water=p=>ground(p)>.05?null:riverAt(rivers,p)
  function note(rule,p,y,owner) {
    const event={rule,p,y,owner}
    events.push(event)
    return event
  }

  function open(h,side,u,w,y,height,kind,sources=[]) {
    const face=faces(h)[side],f={...face,...faceAt(face,u)},p=f.p
    const result={h,side,u,w,y,height,kind,p,f,sources,arch:kind==='door'?archProfile(w,y,height):null}
    openings.push(result)
    return result
  }

  function entrance(h,side,u,w,source,id,level=0) {
    if (h.h<1.35) return
    const f=faces(h)[side]
    w=Math.min(w,f.len*.76)
    u=f.closed?((u%f.len)+f.len)%f.len:clamp(u,w*.57,f.len-w*.57)
    const floor=h.y+level*floorHeight(h)
    if (openings.some(o=>Math.abs(o.y-floor)<1.5 && o.h===h && o.side===side && (o.kind==='door'||o.kind==='grate') && faceDistance(f,o.u,u)<(o.w+w)*.5)) return
    const frame=faceAt(f,u),p=frame.p,outside=add(p,mul(frame.out,.46))
    const grade=ground(outside)
    if (source==='path'&&h.y-grade>=2.34) return
    const draining=source==='path' && h.y<-.22 && (water(outside)||water(p))
    const y=draining?Math.max(.09,h.y+.32):floor
    const o=open(h,side,u,w,y,draining?.60:Math.min(2.18,floorHeight(h)*.88),draining?'grate':'door',[id])
    if (draining) {
      note('drain',p,y+.5,h.id)
      return o
    }
    if (source==='path') note('doorway',p,y+.8,h.id)
    if (!level&&y-grade>.24) {
      steps.push({p,dir:frame.out,width:w+.35,low:grade,high:y,travel:Math.max(.85,(y-grade)*1.26),entrance:true,owner:id})
      note('entranceSteps',p,y+.25,h.id)
    }
    return o
  }

  for (const h of houses) {
    if (h.y-ground([h.x,h.z])>.32) {
      supports.push(h)
    }
    for (const path of paths) {
      for (const f of faces(h)) {
        for (let s=1;s<f.points.length;s++) {
          const a=f.points[s-1],b=f.points[s],start=f.stations[s-1],length=f.stations[s]-start
          for (let i=1;i<path.points.length;i++) {
            const q=intersection(a,b,path.points[i-1],path.points[i])
            if (q) entrance(h,f.side,start+q.t*length,clamp(path.width,.76,2.25),'path',path.id)
          }
        }
        for (const p of path.closed?[]:[path.points[0],path.points.at(-1)]) {
          const q=nearest(p,f.points),start=f.stations[q.segment],length=f.stations[q.segment+1]-start
          const u=start+q.t*length,frame=faceAt(f,u)
          if (q.d<path.width*.48 && dot(frame.out,sub(p,q.p))>=-.04) {
            entrance(h,f.side,u,clamp(path.width,.76,2.25),'path',path.id)
          }
        }
      }
    }
  }
  for (const a of scene.filter(o=>o.type==='door')) {
    const h=houses.find(o=>o.id===a.host)
    if (h) entrance(h,a.side,a.u*faces(h)[a.side].len,a.width??.94,'manual',a.id,Math.min(floors(h)-1,Math.floor(Math.max(0,a.y)/floorHeight(h))))
  }

  for (const barrier of barriers) gaps.push(...resolveGaps(barrier,paths,rivers,ground,water,note))

  for (const path of paths) {
    const pts=samples(path.points,.12)
    let wet=null
    let dry=pts[0]
    let lastStep=null
    for (const item of pts) {
      const {p,dir}=item
      const hit=water(p)
      const y=ground(p)
      if (hit && !wet) wet={start:dry??item,hit}
      if (!hit && wet) {
        const a=wet.start.p, b=p, length=distance(a,b)
        if (length>.34 && !houses.some(h=>inside(h,mix(a,b,.5)))) {
          const bridge=wet.hit.river.width>2.15 || path.width>1.55
          crossings.push({a,b,width:path.width,bridge,owner:path.id})
          note('crossing',mix(a,b,.5),.33,path.id).detail=bridge?'Timber bridge':'Stepping stones'
        }
        wet=null
      }
      if (!hit) dry=item
      if (lastStep && Math.abs(lastStep.y-y)>.18 && !hit) {
        const high=Math.max(y,lastStep.y),low=Math.min(y,lastStep.y)
        const pHigh=lastStep.y<y?p:lastStep.p
        if (!steps.some(s=>distance(s.p,pHigh)<.8)) {
          steps.push({p:pHigh,dir:mul(dir,y>lastStep.y?-1:1),width:path.width+.12,low,high,travel:Math.max(1,(high-low)*1.38),entrance:false,owner:path.id})
          note('terrainSteps',pHigh,high+.2,path.id)
        }
      }
      lastStep={p,y}
    }
  }

  const windows=[]
  const anchors=scene.filter(o=>o.type==='window'&&!o.roofUV).sort((a,b)=>a.y-b.y||a.id-b.id)
  for (const a of anchors) {
    const h=houses.find(o=>o.id===a.host)
    if (!h||h.h<1.1) continue
    const f=faces(h)[a.side]
    let u=clamp(a.u*f.len,0,f.len)
    const w=Math.min(a.width??.78,f.len*.63), height=Math.min(.96,h.h*.46)
    const y=clamp(h.y+a.y,h.y+.15,h.y+h.h-height*.5-.13)
    const frame=faceAt(f,u)
    const grade=ground(add(frame.p,mul(frame.out,.17)))
    if (y-height*.5<=grade+.11) {
      const door=entrance(h,a.side,u,Math.max(.76,w),'window',a.id)
      if (door) note('lowWindow',door.p,door.y+.9,a.id)
      continue
    }
    const doors=openings.filter(o=>o.h===h&&o.side===a.side&&o.kind!=='corner'&&
      o.y<y+height*.5+.1&&o.y+o.height>y-height*.5-.1)
    const margin=o=>(o.w+w)*.5+.16
    const clear=t=>doors.every(o=>faceDistance(f,o.u,t)>=margin(o)-1e-5)
    if (!clear(u)) {
      const candidates=doors.flatMap(o=>[o.u-margin(o),o.u+margin(o)])
        .map(t=>f.closed?(t+f.len)%f.len:t)
        .filter(t=>(f.closed||t>w*.52&&t<f.len-w*.52)&&clear(t))
      const closest=candidates.sort((a,b)=>faceDistance(f,u,a)-faceDistance(f,u,b))[0]
      if (closest===undefined||faceDistance(f,u,closest)>.48) continue
      u=closest
    }
    if (!f.closed&&(u<w*.52 || f.len-u<w*.52)) {
      const atEnd=f.len-u<u
      const s=(a.side+(atEnd?1:3))%4, other=faces(h)[s]
      open(h,a.side,atEnd?f.len-w*.28:w*.28,w*.75,y,height,'corner',[a.id])
      open(h,s,atEnd?w*.25:other.len-w*.25,w*.75,y,height,'corner',[a.id])
      note('cornerWindow',atEnd?f.b:f.a,y,a.id)
      continue
    }
    windows.push({h,side:a.side,u,w,y,height,id:a.id})
  }
  windows.sort((a,b)=>a.h.id-b.h.id||a.side-b.side||a.u-b.u)
  const runs=[]
  for (const v of windows) {
    const lo=v.u-v.w*.5,hi=v.u+v.w*.5,last=runs.at(-1)
    if (last&&last.h===v.h&&last.side===v.side&&Math.abs(v.y-last.y)<=.25&&lo<=last.hi+.21) {
      last.hi=Math.max(last.hi,hi)
      last.sources.push(v.id)
    } else {
      runs.push({...v,lo,hi,sources:[v.id]})
    }
  }
  for (let i=0;i<runs.length;i++) {
    const v=runs[i],f=faces(v.h)[v.side]
    if (f.closed&&(i===0||runs[i-1].h!==v.h)) {
      let end=i
      while (end+1<runs.length&&runs[end+1].h===v.h) end++
      const last=runs[end]
      if (end>i&&Math.abs(last.y-v.y)<=.25&&v.lo+f.len<=last.hi+.21) {
        v.lo=last.lo-f.len
        v.hi=Math.max(v.hi,last.hi-f.len)
        v.sources.push(...last.sources)
        runs.splice(end,1)
      }
    }
    const center=(v.lo+v.hi)*.5,u=f.closed?((center%f.len)+f.len)%f.len:center
    const o=open(v.h,v.side,u,Math.min(v.hi-v.lo,f.len),v.y,v.height,'window',v.sources)
    if (v.sources.length>1) note('merged',o.p,o.y,v.id)
  }
  for (let i=0;i<houses.length;i++) {
    const a=houses[i]
    for (const b of houses.slice(i+1)) {
      const polygon=roofOverlap(a,b)
      if (!polygon) continue
      const contour=roofContours(a,b)
      joins.push({a,b,polygon,contour})
      if (!hasRoof(a)||!hasRoof(b)) continue
      const line=contour.sort(([p,q],[r,s])=>distance(r,s)-distance(p,q))[0]
      const p=line?mix(...line,.5):mul(polygon.reduce(add,[0,0]),1/polygon.length)
      const yA=roofHeight(a,p),yB=roofHeight(b,p)
      if (Math.abs(yA-yB)>1.35 || distance(polygon[0],p)<.14) continue
      const y=Math.max(yA,yB)+.12
      nests.push({p,y,house:a.id})
      note('nest',p,y+.1,a.id)
    }
  }
  for (const a of scene.filter(o=>o.type==='chimney')) {
    const h=houses.find(o=>o.id===a.host)
    if (!h||!hasRoof(h)) continue
    const external=h.type==='house'&&Math.abs(a.y)>.94
    const local=[clamp(a.u*2-1,-.88,.88)*h.w*.5,external?Math.sign(a.y)*(h.d*.5+.15):clamp(a.y,-.85,.85)*h.d*.5]
    let p=housePoint(h,local),w=.62,height=.89
    const hit=houses.find(b=>b!==h&&inside(b,p,.68)&&roofHeight(b,p)>=roofHeight(h,p)-.65)
    if (hit) {
      const away=norm(sub(local,houseLocal(h,[hit.x,hit.z])))
      const offset=add(local,mul(away,.39))
      p=housePoint(h,[clamp(offset[0],-h.w*.41,h.w*.41),clamp(offset[1],-h.d*.41,h.d*.41)])
      w=.38
      height=.66
      note('chimney',p,roofHeight(h,p)+height,a.id)
    }
    const shaft=external&&!hit
    if (shaft) height+=h.pitch*.72
    chimneys.push({p,w,height,h,id:a.id,local:houseLocal(h,p),base:shaft?ground(p):null})
  }

  const d={houses,rivers,paths,barriers,strokes,events,openings,gaps,crossings,steps,supports,joins,nests,chimneys,decorations,ground,water}
  Object.assign(d,contacts(d,note))
  Object.assign(d,architecture(scene,d,open,note))
  const patches=scene.filter(o=>o.type==='flower')
  const wetPatches=new Set()
  for (const site of flowerSites(patches).values()) {
    if (houses.some(h=>inside(h,site.p))) continue
    if ([...paths,...barriers].some(s=>nearest(site.p,s.points).d<s.width*.5+.025)) continue
    if (d.occupied.items.some(b=>b.low<ground(site.p)+.48&&Math.abs(dot(sub(site.p,b.p),b.dir))<b.width*.5&&
        Math.abs(dot(sub(site.p,b.p),b.out))<b.depth*.5)) continue
    const wet=water(site.p)
    if (wet && random(site.seed,31)<.50) continue
    const y=wet?.071:ground(site.p)
    decorations.push({type:wet?'lilySite':'flowerSite',p:site.p,y,seed:site.seed,id:site.owner})
    if (wet && !wetPatches.has(site.owner)) {
      wetPatches.add(site.owner)
      note('lilies',site.p,y+.16,site.owner)
    }
  }

  const attachmentHosts=[...houses,...barriers.filter(o=>o.type==='wall')]
  for (const o of scene.filter(o=>['decor','lantern'].includes(o.type))) {
    const p=[o.x,o.z]
    let attach=attachment(attachmentHosts,p,1.23)
    if (attach&&isBuilding(attach.host)&&attach.d<=.82) attach=fitDecoration(attach,o.type,d)
    const thickness=attach?.host.type==='wall'?widthAt(attach.host,attach.station)*.5:0
    const nearWall=attach && attach.d<=.82+thickness
    const mount=thickness?clamp(wallHeight(attach.host,attach.station)-.26,.18,1.56):1.56
    if (o.type==='lantern') {
      const q=nearWall?add(attach.p,mul(attach.out,thickness+.27)):p
      const y=nearWall?(attach.host.y??ground(q))+mount:ground(q)+.91
      decorations.push({type:'lantern',p:q,y,id:o.id,attach:nearWall?attach:null})
      if (nearWall) note('wallLantern',q,y,o.id)
    } else {
      const q=nearWall?add(attach.p,mul(attach.out,thickness+.09)):p
      decorations.push({type:nearWall?'ivy':'flowers',p:q,y:attach?.host.y??ground(p),id:o.id,attach})
      if (nearWall) note('ivy',q,(attach.host.y??ground(p))+Math.min(mount,1.15),o.id)
    }
  }

  return d
}
