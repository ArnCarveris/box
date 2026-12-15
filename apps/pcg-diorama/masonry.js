import {battlementScale} from './contacts.js'
import {heightAt,widthAt} from './profiles.js'
import {add,archPoint,atStation,clamp,mix,mul,point3,random,sub} from './geometry.js'
import {divide,freeIntervals} from './layout.js'
import {faceAt,outline} from './surfaces.js'

const angle=dir=>Math.atan2(dir[1],dir[0])

export function corbel(m,c,{h,tip,drop}) {
  const center=[h.x,h.z],count=clamp(Math.round(drop/.18),3,7)
  for (let row=0;row<count;row++) {
    const t=row/count,shift=sub(mix(center,tip,t),center)
    const radius=(h.w*.5+.105)*(1-t**1.42*.98)
    const bottom=h.y-drop*(row+1)/count,top=h.y-t*drop+(row?0:.09)
    const ring=outline(h,radius,radius).map(p=>add(p,shift))
    const middle=add(center,shift)
    const at=(p,y,r=1)=>point3(mix(middle,p,r),y)
    for (let i=0;i<ring.length;i++) {
      const p=ring[i],q=ring[(i+1)%ring.length]
      const stone=mul(c.pale,.96+random(Math.floor((i+row%2)*.5),row)*.22)
      const lip=bottom+(top-bottom)*.17
      m.quad(at(p,top),at(q,top),at(q,lip),at(p,lip),stone)
      m.quad(at(p,lip),at(q,lip),at(q,bottom,.96),at(p,bottom,.96),mul(stone,.66))
      m.tri(point3(middle,bottom),at(p,bottom,.96),at(q,bottom,.96),stone)
      m.tri(point3(middle,top),at(q,top),at(p,top),stone)
    }
  }
}

function pier(m,c,p,dir,lo,hi,width,depth) {
  const stone=(y,height,w,d,color)=>m.box(point3(p,y),[w,height,d],color,angle(dir))
  const n=Math.ceil((hi-lo)/.32),step=(hi-lo)/n
  for (let i=0;i<n;i++) {
    const size=i%2?.046:0
    stone(lo+(i+.5)*step,step-.009,width+size,depth-size,mul(c.pale,.81+random(i,n)*.16))
  }
  stone(lo+.085,.17,width+.1,depth+.11,c.stone)
  stone(hi-.035,.095,width+.07,depth+.07,c.stone)
  stone(hi+.054,.1,width+.13,depth+.13,c.pale)
}

export function joints(m,c,d,preview) {
  for (const {a,b,p,out,low,high,ends} of d.seams) {
    m.ghost=preview===a.id||preview===b.id
    const dir=faceAt(ends[0].f,ends[0].u).dir
    const q=add(p,mul(out,.058))
    if ([a,b].some(h=>h.masonry||h.type==='tower'&&!h.timber)) {
      pier(m,c,q,dir,low,high-.11,.28,.28)
    } else {
      const block=(y,w,h,col)=>m.box(point3(q,y),[w,h,w],col,angle(dir))
      block((low+high)*.5,.2,high-low,c.oak)
      for (const y of [low+.14,high-.16]) {
        block(y,.27,.19,c.lightOak)
        block(y,.29,.055,c.iron)
      }
    }
  }
  for (const {h,wall,p,frame,low,high,width} of d.abutments) {
    m.ghost=preview===wall.id||preview===h.id
    pier(m,c,add(p,mul(frame.out,.15)),frame.dir,low,high,width,.54)
  }
  for (const {wall,fence,p,dir,station,fenceStation} of d.fenceJoints) {
    m.ghost=preview===wall.id||preview===fence.id
    const y=d.ground(p)
    pier(m,c,p,dir,y,y+Math.max(heightAt(fence,fenceStation)+.19,heightAt(wall,station)+.2),.49,widthAt(wall,station)+.35)
  }
  m.ghost=false
}

export function archTrim(m,c,{barrier,station,arch}) {
  const at=(u,y,depth)=>{
    const s=station+u,{p,dir}=atStation(barrier,s)
    const end=add(p,mul(dir,s-clamp(s,0,barrier.length)))
    return point3(add(end,mul([-dir[1],dir[0]],depth)),y)
  }
  const n=2*Math.ceil((arch.radius+arch.rise)*2.4)+1
  const half=Math.max(...[-1,0,1].map(k=>widthAt(barrier,station+k*arch.radius)))*.5+.125
  for (let i=0;i<n;i++) {
    const key=i===(n-1)/2,depth=half+(key?.052:0)
    const width=key?.29:.21
    const light=mul(c.pale,key?1.13:.84+random(i,barrier.id)*.2)
    const corners=[archPoint(arch,i,n,-.008),archPoint(arch,i+1,n,-.008),
      archPoint(arch,i+1,n,width),archPoint(arch,i,n,width)]
    const front=corners.map(p=>at(...p,depth)),back=corners.map(p=>at(...p,-depth))
    m.quad(...front,light)
    m.quad(...back.slice().reverse(),light)
    for (let k=0;k<4;k++) {
      const j=(k+1)%4
      m.quad(front[k],back[k],back[j],front[j],light)
    }
  }
  for (const sign of [-1,1]) {
    const u=sign*(arch.radius+.101)
    const {dir}=atStation(barrier,station+u)
    const n=Math.max(1,Math.round(arch.spring/.28)),step=arch.spring/n
    for (let i=0;i<n;i++) {
      m.box(at(u,arch.base+step*(i+.5),0),[.22,step-.005,half*2],
        mul(c.pale,.86+random(i,sign)*.18),angle(dir))
    }
    m.box(at(u,arch.base+arch.spring-.052,0),[.32,.11,half*2+.08],c.pale,angle(dir))
    m.box(at(u,arch.base+.076,0),[.31,.15,half*2+.1],c.stone,angle(dir))
  }
}

function fieldstone(m,p,dir,y,w,h,d,col,seed,grade) {
  const side=[-dir[1],dir[0]]
  const edges=[]
  for (const [x,z] of [[1,1],[-1,1],[-1,-1],[1,-1]]) {
    const cut=.1+random(seed,x+3*z)*.19
    const corner=(u,v)=>add(p,add(mul(dir,x*w*u),mul(side,z*d*v)))
    const pair=[corner(.5-cut,.5),corner(.5,.5-cut)]
    edges.push(...(x===z?pair.reverse():pair))
  }
  const point=(i,scale,dy)=>{
    const q=mix(p,edges[i],scale)
    return point3(q,y+h*dy+grade*((q[0]-p[0])*dir[0]+(q[1]-p[1])*dir[1]))
  }
  for (let i=0;i<edges.length;i++) {
    const j=(i+1)%edges.length
    const a=point(i,.86,.5),b=point(j,.86,.5)
    m.quad(point(i,.95,-.5),point(j,.95,-.5),point(j,1,.26),point(i,1,.26),col)
    m.quad(point(i,1,.26),point(j,1,.26),b,a,mul(col,1.06))
    m.tri(a,b,point3(p,y+h*.5),col)
    m.tri(point(j,.95,-.5),point(i,.95,-.5),point3(p,y-h*.5),col)
  }
}

export function courses(m,c,d,b,gates) {
  for (const run of b.finishes) courseRun(m,c,d,b,gates,run)
}

function courseRun(m,c,d,b,gates,{start,end,style}) {
  const clear=(y,margin)=>freeIntervals(start,end,gates.flatMap(g=>{
    const base=y(clamp(g.station,start,end))
    if (base>g.arch.spring+g.arch.rise+.3) return []
    const t=clamp((base-g.arch.spring)/(g.arch.rise+.29),0,1)
    const w=(g.arch.radius+.21)*Math.sqrt(1-t*t)+margin
    return [[g.station-w,g.station+w]]
  }),.09)
  const height=s=>heightAt(b,s)
  const grade=(a,z)=>(height(z)-height(a))/(z-a)
  const block=(s,y,w,h,extra,col,slope=0)=>{
    const {p,dir}=atStation(b,s)
    m.box(point3(p,d.ground(p)+y),[w,h,widthAt(b,s)+extra],col,angle(dir),0,slope)
  }
  const row=(offset,h,extra,size,col,top=false)=>{
    const y=s=>offset+(top?height(s):0)
    for (const [a,z] of clear(s=>y(s)-h*.5,-.024)) {
      const stops=divide(a,z,size)
      for (let i=1;i<stops.length;i++) {
        const u=stops[i-1],v=stops[i]
        block((u+v)*.5,(y(u)+y(v))*.5,v-u-.008,h,extra,mul(col,.92+random(i,b.id)*.14),top?grade(u,v):0)
      }
    }
  }
  if (style==='rubble') {
    const n=Math.ceil(Math.max(height(start),height(end),...b.knots.filter(s=>s>start&&s<end).map(height))/.25)
    for (let i=0;i<n;i++) for (const [a,z] of clear(s=>height(s)*i/n,-.04)) {
      let s=a
      for (let j=0;s<z;j++) {
        const seed=i*71+j+b.id*13
        const stop=s+.29+random(seed)*.45,v=stop+.23>z?z:stop,mid=(s+v)*.5
        const cap=i===n-1?.045+random(seed,7)*.12:0
        const col=mul(mix(c.stone,c.pale,random(seed,1)*.48),.74+random(seed,2)*.35)
        const {p,dir}=atStation(b,mid),step=height(mid)/n
        fieldstone(m,p,dir,d.ground(p)+step*(i+.5)+cap*.5,v-s+.009,step+.008+cap,
          widthAt(b,mid)+.085+random(seed,4)*.14,col,seed,grade(s,v)*(i+.5)/n)
        s=v
      }
    }
    return
  }
  row(.068,.146,.14,.52,c.stone,true)
  if (style!=='castleWall') return
  row(.19,.38,.25,.68,c.stone)
  row(.43,.1,.17,.64,c.pale)
  row(-.24,.18,.16,.58,c.pale,true)
  for (const [a,z] of clear(height,.05)) {
    if (z-a<.42) continue
    const n=Math.max(1,Math.round((z-a)/1.14))
    for (let i=0;i<n;i++) {
      const s=a+(i+.5)*(z-a)/n,w=Math.min(.64,(z-a)/n*.72)
      const strength=battlementScale(b,s)
      if (strength<.09) continue
      const lo=Math.min(height(s-w*.5),height(s+w*.5)),top=height(s)+.13+.51*strength
      block(s,(lo+top)*.5,w,top-lo,0,c.stone)
      block(s,top,w+.075,.085,.07,c.pale)
    }
  }
  for (const [a,z] of clear(()=>0,.24)) {
    if (z-a<.84) continue
    const n=Math.ceil((z-a)/3.42)
    for (let i=0;i<n;i++) {
      const s=a+(i+.5)*(z-a)/n,top=height(s)
      block(s,top*.46,.54,top*.92,.34,c.mortar)
      block(s,.37,.71,.74,.55,c.stone)
      block(s,.77,.75,.12,.59,c.pale)
      block(s,top-.43,.67,.23,.46,c.stone)
      block(s,top-.23,.76,.16,.52,c.pale)
    }
  }
}
