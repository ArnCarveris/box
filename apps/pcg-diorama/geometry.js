export const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v))
export const dot = (a,b) => a.reduce((v,x,i) => v+x*b[i], 0)
export const add = (a,b) => a.map((v,i) => v+b[i])
export const sub = (a,b) => a.map((v,i) => v-b[i])
export const mul = (a,k) => a.map(v => v*k)
export const cross = (a,b) => [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]]
export const norm = a => mul(a, 1/(Math.hypot(...a) || 1))
export const mix = (a,b,t) => add(a,mul(sub(b,a),t))
export const distance = (a,b) => Math.hypot(...sub(a,b))
export const random = (x,y=0) => {
  const n = Math.sin(x*127.1+y*311.7)*43758.5453123
  return n-Math.floor(n)
}
export const point3 = ([x,z],y) => [x,y,z]
export const point2 = ([x,y,z]) => [x,z]

export function triangleHit(ray,a,b,c) {
  const u=sub(b,a),v=sub(c,a),normal=cross(ray.dir,v)
  const det=dot(u,normal)
  if (Math.abs(det)<1e-7) return null
  const d=sub(ray.origin,a),s=dot(d,normal)/det
  const q=cross(d,u),t=dot(ray.dir,q)/det
  const depth=dot(v,q)/det
  return s>=0&&t>=0&&s+t<=1&&depth>=0?depth:null
}

export function closest(p,a,b) {
  const d = sub(b,a)
  const t = clamp(dot(sub(p,a),d)/(dot(d,d) || 1),0,1)
  const q = mix(a,b,t)
  return {t,p:q,d:distance(p,q)}
}

export function nearest(p,points) {
  let best=Infinity, segment=0, t=0
  for (let i=1;i<points.length;i++) {
    const a=points[i-1],b=points[i]
    const x=b[0]-a[0],z=b[1]-a[1],px=p[0]-a[0],pz=p[1]-a[1]
    const u=clamp((px*x+pz*z)/(x*x+z*z||1),0,1)
    const dx=px-x*u,dz=pz-z*u,d=dx*dx+dz*dz
    if (d<best) {
      best=d
      segment=i-1
      t=u
    }
  }
  return {d:Math.sqrt(best),p:points.length>1?mix(points[segment],points[segment+1],t):p,segment,t}
}

export function intersection(a,b,c,d) {
  if (Math.max(a[0],b[0])<Math.min(c[0],d[0]) || Math.max(c[0],d[0])<Math.min(a[0],b[0]) ||
      Math.max(a[1],b[1])<Math.min(c[1],d[1]) || Math.max(c[1],d[1])<Math.min(a[1],b[1])) return null
  const ux=b[0]-a[0],uz=b[1]-a[1],vx=d[0]-c[0],vz=d[1]-c[1]
  const qx=c[0]-a[0],qz=c[1]-a[1],den=ux*vz-uz*vx
  if (Math.abs(den)<1e-6) return null
  const t=(qx*vz-qz*vx)/den, s=(qx*uz-qz*ux)/den
  return t>=0 && t<=1 && s>=0 && s<=1 ? {p:mix(a,b,t),t,s} : null
}

export function samples(points,step) {
  const out=[]
  let left=0
  for (let i=1;i<points.length;i++) {
    const length=distance(points[i-1],points[i])
    if (length<0.00001) continue
    const dir=norm(sub(points[i],points[i-1]))
    while (left<=length) {
      out.push({p:add(points[i-1],mul(dir,left)),dir})
      left+=step
    }
    left-=length
  }
  return out
}

export function spline(knots,closed=false,lines=[]) {
  closed=closed&&knots.length>=3
  if(closed)knots=[...knots,knots[0]]
  const points=[knots[0]], stations=[0], spans=[], knotStations=[0]
  for (let i=0;i<knots.length-1;i++) {
    const b=knots[i], c=knots[i+1]
    const length=distance(b,c)
    if (length<.0001) {
      knotStations.push(stations.at(-1))
      continue
    }
    const a=knots[i-1]??(closed?knots.at(-2):sub(mul(b,2),c))
    const d=knots[i+2]??(closed?knots[1]:sub(mul(c,2),b))
    const t1=Math.max(.001,Math.sqrt(distance(a,b)))
    const t2=t1+Math.sqrt(length)
    const t3=t2+Math.max(.001,Math.sqrt(distance(c,d)))
    const count=Math.max(3,Math.ceil(length/.42))
    for (let j=1;j<=count;j++) {
      const t=t1+(t2-t1)*j/count
      const left=mix(a,b,t/t1)
      const middle=mix(b,c,(t-t1)/(t2-t1))
      const right=mix(c,d,(t-t2)/(t3-t2))
      const p=j===count?c:lines[i]?mix(b,c,j/count):mix(mix(left,middle,t/t2),mix(middle,right,(t-t1)/(t3-t1)),(t-t1)/(t2-t1))
      stations.push(stations.at(-1)+distance(points.at(-1),p))
      points.push(p)
      spans.push(i)
    }
    knotStations.push(stations.at(-1))
  }
  return {closed,points,stations,spans,knots:knotStations,length:stations.at(-1)}
}

export function atStation(curve,s) {
  const {points,stations}=curve
  if (points.length<2) return {p:points[0],dir:[1,0]}
  let lo=0, hi=stations.length-1
  s=clamp(s,0,curve.length)
  while (hi-lo>1) {
    const mid=(lo+hi)>>1
    if (stations[mid]<=s) lo=mid
    else hi=mid
  }
  return {p:mix(points[lo],points[hi],(s-stations[lo])/(stations[hi]-stations[lo])),
    dir:norm(sub(points[hi],points[lo]))}
}

export function joinOffset(points,index,radius) {
  const p=points[index]
  const seam=(index===0||index===points.length-1)&&points.length>3&&distance(points[0],points.at(-1))<.00001
  const a=points[index-1]??(seam?points.at(-2):null),b=points[index+1]??(seam?points[1]:null)
  const before=a?norm(sub(p,a)):norm(sub(b,p))
  const after=b?norm(sub(b,p)):before
  const n=norm([-before[1]-after[1],before[0]+after[0]])
  return mul(n,radius/Math.max(.5,dot(n,[-after[1],after[0]])))
}

export function archProfile(width,base,height,rise=width*.5) {
  const radius=width*.5
  return {radius,base,spring:height-rise,rise}
}

export function archPoint(arch,i,count,offset=0) {
  const a=Math.PI*i/count, r=arch.radius+offset
  return [Math.cos(a)*r,arch.base+arch.spring+Math.sin(a)*(arch.rise+offset)]
}

export const cutRect=0, cutArch=1, cutRoof=2, cutVolume=3, cutOriented=4, cutPointed=5
export const cutWords=8

export function color(hex) {
  return [0,2,4].map(i => parseInt(hex.slice(i,i+2),16)/255)
}

export class Mesh {
  constructor(capacity=0) {
    this.vertices=capacity?new Float32Array(capacity*13):[]
    this.used=0
  }
  groups=[{zones:[],owner:0,trim:false}]
  buildings=[]
  ghost=false
  clip=0

  building(roof,h) {
    return this.buildings.push([
      ...roof.center,roof.halfWidth,roof.halfDepth,
      ...roof.xAxis,roof.ridge,roof.pitch,
      roof.id,roof.kind+(roof.flare?4:0),roof.round?1:0,roof.gallery??0,
      h.w*.5,h.d*.5,roof.base,roof.wallTop
    ])-1
  }

  group(owner=0,trim=false) {
    return this.groups.push({zones:[],owner,trim})-1
  }

  exclude(group,kind,u,v,w,h,rise=0) {
    this.groups[group].zones.push([kind,u,v,w,h,rise,0,0])
  }

  excludeOriented(group,[x,y],w,h,[u,v]) {
    this.groups[group].zones.push([cutOriented,x,y,w,h,u,v,0])
  }

  excludeBuilding(group,kind,index) {
    this.groups[group].zones.push([kind,index,0,0,0,0,0,0])
  }

  tri(a,b,c,col,material=0,group=this.clip,uv=[[a[0],a[2]],[b[0],b[2]],[c[0],c[2]]],normal) {
    const n=normal ?? norm(cross(sub(b,a),sub(c,a)))
    const mat=material+(this.ghost?16:0)
    if (this.vertices instanceof Float32Array) {
      if (this.used+39>this.vertices.length) {
        const next=new Float32Array(Math.max(this.vertices.length*2,this.used+39))
        next.set(this.vertices)
        this.vertices=next
      }
      const v=this.vertices
      for (let i=0;i<3;i++) {
        const p=i===0?a:i===1?b:c,j=this.used
        v[j]=p[0];v[j+1]=p[1];v[j+2]=p[2]
        v[j+3]=n[0];v[j+4]=n[1];v[j+5]=n[2]
        v[j+6]=col[0];v[j+7]=col[1];v[j+8]=col[2]
        v[j+9]=uv[i][0];v[j+10]=uv[i][1];v[j+11]=group;v[j+12]=mat
        this.used+=13
      }
    } else {
      for (const [i,p] of [a,b,c].entries()) this.vertices.push(...p,...n,...col,...uv[i],group,mat)
    }
  }

  quad(a,b,c,d,col,material=0,group=this.clip,uv=[point2(a),point2(b),point2(c),point2(d)],normal) {
    this.tri(a,b,c,col,material,group,[uv[0],uv[1],uv[2]],normal)
    this.tri(a,c,d,col,material,group,[uv[0],uv[2],uv[3]],normal)
  }

  box(p,size,col,angle=0,mat=0,grade=0,crossGrade=0) {
    const [x,y,z]=size.map(v=>v/2), c=Math.cos(angle), s=Math.sin(angle)
    const v=(dx,dy,dz)=>add(p,[dx*c-dz*s,dy+grade*dx+crossGrade*dz,dx*s+dz*c])
    const a=v(-x,-y,-z), b=v(-x,-y,z), d=v(x,-y,-z), e=v(x,-y,z)
    const A=v(-x,y,-z), B=v(-x,y,z), D=v(x,y,-z), E=v(x,y,z)
    this.quad(a,d,e,b,col,mat)
    this.quad(A,B,E,D,col,mat)
    this.quad(a,A,D,d,col,mat)
    this.quad(b,e,E,B,col,mat)
    this.quad(a,b,B,A,col,mat)
    this.quad(d,D,E,e,col,mat)
  }

  tube(a,b,r0,r1,col,sides=8,group=this.clip) {
    const axis=norm(sub(b,a))
    if (distance(a,b)<0.0001) return
    const u=norm(cross(axis,Math.abs(axis[1])>.9?[1,0,0]:[0,1,0])), v=cross(axis,u)
    for (let i=0;i<sides;i++) {
      const radial=j=>add(mul(u,Math.cos(j*2*Math.PI/sides)),mul(v,Math.sin(j*2*Math.PI/sides)))
      const p=radial(i),q=radial(i+1)
      this.quad(add(a,mul(p,r0)),add(a,mul(q,r0)),add(b,mul(q,r1)),add(b,mul(p,r1)),col,0,group)
      if (r1>0) this.tri(b,add(b,mul(p,r1)),add(b,mul(q,r1)),col,0,group)
    }
  }

  gem(p,size,col,sides=8) {
    const [rx,ry,rz]=size
    const point=(i,y,r)=>add(p,[Math.cos(i*2*Math.PI/sides)*rx*r,y,Math.sin(i*2*Math.PI/sides)*rz*r])
    for (let i=0;i<sides;i++) {
      const tint=mul(col,.88+.20*random(i,p[0]))
      this.tri(point(i,0,1),point(i+1,0,1),point(i,.85*ry,0),tint)
      this.tri(point(i+1,0,1),point(i,0,1),point(i,-.65*ry,0),tint)
    }
  }

  ribbon(points,width,y,col,mat=0) {
    for (let i=1;i<points.length;i++) {
      const a=points[i-1], b=points[i]
      const u=joinOffset(points,i-1,width/2),v=joinOffset(points,i,width/2)
      this.quad(point3(add(a,u),y(a)),point3(add(b,v),y(b)),point3(sub(b,v),y(b)),point3(sub(a,u),y(a)),col,mat,0,
        undefined,[0,1,0])
    }
  }

  buffers() {
    const ranges=new Uint32Array(this.groups.length*4)
    const packed=[]
    for (const [i,group] of this.groups.entries()) {
      ranges.set([packed.length/cutWords,group.zones.length,group.owner,Number(group.trim)],i*4)
      for (const cut of group.zones) packed.push(...cut)
    }
    return {
      vertices:this.vertices instanceof Float32Array?this.vertices.subarray(0,this.used):new Float32Array(this.vertices),
      ranges,
      buildings:new Float32Array(this.buildings.length?this.buildings.flat():16),
      zones:new Float32Array(packed.length?packed:cutWords),
      cuts:packed.length/cutWords
    }
  }
}
