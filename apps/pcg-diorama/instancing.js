import {Mesh,distance,dot,sub} from './geometry.js'

const stride=16
const words=key=>key==='strip'?24:stride

export function batchStats(batches,rebuilt,start,baseBytes){
  const stats={rebuilt,total:batches.length,instances:0,bytes:baseBytes,ms:0}
  for(const b of batches){
    stats.bytes+=b.vertices.byteLength
    for(const s of b.streams){
      stats.instances+=s.data.length/words(s.key)
      stats.bytes+=s.data.byteLength
    }
  }
  stats.ms=performance.now()-start
  return stats
}

export class InstanceMesh extends Mesh {
  streams=new Map()
  emitters=[]
  constructor(){super(1536)}
  instance(key,a,b,c,d){
    let stream=this.streams.get(key)
    if(!stream)this.streams.set(key,stream=[])
    stream.push(...a,...b,...c,...d)
  }
  strip(a,b,c,d,col,mat,u0,v0,u1,v1){
    let data=this.streams.get('strip')
    if(!data)this.streams.set('strip',data=[])
    data.push(...a,u0,...b,this.clip,...col,mat+(this.ghost?16:0),...c,v0,...d,u1,v1,0,0,0)
  }
  box(p,size,color,angle=0,mat=0,grade=0,cross=0){
    const thin=Math.max(...size)<1.6||size.filter(v=>v<.15).length>=2
    const key=thin?'fineBox':'box'
    this.instance(key,[...p,-1],[...size,this.clip],[...color,mat+(this.ghost?16:0)],[Math.cos(angle),Math.sin(angle),grade,cross])
  }
  tube(a,b,r0,r1,color,sides=8,group=this.clip){
    if(distance(a,b)<.0001)return
    const key=sides>18?'round':sides>7?'pipe':Math.max(r0,r1)<.095?'wire':'beam'
    this.instance(key,[...a,r0],[...b,group],[...color,this.ghost?16:0],[r1,0,0,0])
  }
  translateY(offset){
    for(let i=1;i<this.used;i+=13)this.vertices[i]+=offset
    for(const [key,values] of this.streams){
      const indices=key==='strip'?[1,5,13,17]:key==='box'||key==='fineBox'?[1]:[1,5]
      for(let i=0;i<values.length;i+=words(key))for(const j of indices)values[i+j]+=offset
    }
    for(const e of this.emitters)e[1]+=offset
  }
  finish(verticesNeeded=true){
    const streams=Array.from(this.streams,([key,values])=>({key,data:new Float32Array(values)}))
    const vertices=verticesNeeded?this.vertices.slice(0,this.used):new Float32Array()
    return {vertices,groups:this.groups,streams,emitters:this.emitters}
  }
}

const sides={round:36,pipe:12,beam:6,wire:4}
function prototype(key){
  if(key==='strip'){
    const data=new Float32Array(6*13)
    for(let i=0;i<6;i++)data[i*13]=[0,1,2,0,2,3][i]
    return data
  }
  const m=new Mesh()
  if(sides[key])m.tube([0,0,0],[0,1,0],1,1,[1,1,1],sides[key])
  else m.box([0,0,0],[1,1,1],[1,1,1])
  return m.buffers().vertices
}

export const instanceLayout=strip=>({
  arrayStride:(strip?24:stride)*4,stepMode:'instance',
  attributes:Array.from({length:strip?6:4},(_,i)=>({shaderLocation:6+i,offset:i*16,format:'float32x4'}))
})

export const instanceShader=`
struct Instance {
  @location(6) a:vec4f,
  @location(7) b:vec4f,
  @location(8) color:vec4f,
  @location(9) extra:vec4f,
}
fn expand(v:Vertex,i:Instance)->Vertex {
  var p:vec3f;
  var n:vec3f;
  if(i.a.w<0.){
    let x=vec3f(i.extra.x,0.,i.extra.y);
    let z=vec3f(-i.extra.y,0.,i.extra.x);
    let q=i.b.xyz*v.p;
    p=i.a.xyz+x*q.x+z*q.z+vec3f(0.,q.y+dot(q.xz,i.extra.zw),0.);
    n=normalize(x*(v.n.x-i.extra.z*v.n.y)+z*(v.n.z-i.extra.w*v.n.y)+vec3f(0.,v.n.y,0.));
  }else{
    let axis=i.b.xyz-i.a.xyz;
    let y=normalize(axis);
    let x=normalize(cross(y,select(vec3f(0,1,0),vec3f(1,0,0),abs(y.y)>.9)));
    let z=cross(y,x);
    p=i.a.xyz+axis*v.p.y-(x*v.p.z+z*v.p.x)*mix(i.a.w,i.extra.x,v.p.y);
    n=normalize(y*(v.n.y+(1.-abs(v.n.y))*(i.a.w-i.extra.x)/length(axis))-x*v.n.z-z*v.n.x);
  }
  return Vertex(p,n,i.color.rgb,p.xz,i.b.w,i.color.w);
}
struct Strip {
  @location(6) a:vec4f,
  @location(7) b:vec4f,
  @location(8) color:vec4f,
  @location(9) c:vec4f,
  @location(10) d:vec4f,
  @location(11) params:vec4f,
}
fn expandStrip(v:Vertex,i:Strip,index:u32)->Vertex {
  let corner=u32(v.p.x);
  let pts=array<vec3f,4>(i.a.xyz,i.b.xyz,i.c.xyz,i.d.xyz);
  let ab=select(i.b.xyz,i.c.xyz,index>=3u)-i.a.xyz;
  let ac=select(i.c.xyz,i.d.xyz,index>=3u)-i.a.xyz;
  let uv=vec2f(select(i.a.w,i.d.w,corner>=2u),select(i.c.w,i.params.x,corner==1u||corner==2u));
  return Vertex(pts[corner],normalize(cross(ab,ac)),i.color.rgb,uv,i.b.w,i.color.w);
}
@vertex fn stripVertex(v:Vertex,i:Strip,@builtin(vertex_index) index:u32)->Fragment{return projectScene(expandStrip(v,i,index));}
@vertex fn stripShadow(v:Vertex,i:Strip,@builtin(vertex_index) index:u32)->Fragment{return projectShadow(expandStrip(v,i,index));}
@vertex fn instanceVertex(v:Vertex,i:Instance)->Fragment{return projectScene(expand(v,i));}
@vertex fn instanceShadow(v:Vertex,i:Instance)->Fragment{return projectShadow(expand(v,i));}
`

export function instanceRenderer(device,pipelines){
  const templates=new Map(),resident=new Map()
  const stats={uploaded:0,submitted:0,culled:0}
  const upload=(data,offset,index,step)=>{
    if(!data.length)return
    const buffer=device.createBuffer({size:data.byteLength,usage:GPUBufferUsage.VERTEX|GPUBufferUsage.COPY_DST,mappedAtCreation:true})
    const mapped=new Float32Array(buffer.getMappedRange())
    mapped.set(data)
    if(offset)for(let i=index;i<mapped.length;i+=step)mapped[i]+=offset
    buffer.unmap()
    stats.uploaded+=data.byteLength
    return buffer
  }
  function update(batches=[]){
    stats.uploaded=0
    const current=new Set(batches)
    for(const b of batches){
      const offset=b.groupOffset??0
      const old=resident.get(b)
      if(!old||old.offset!==offset){
        old?.release()
        const vertices=upload(b.vertices,offset,11,13)
        const streams=b.streams.map(({key,data})=>{
          if(!templates.has(key)){
            const unit=prototype(key)
            templates.set(key,{buffer:upload(unit,0),count:unit.length/13})
          }
          return {key,unit:templates.get(key),buffer:upload(data,offset,7,words(key)),count:data.length/words(key)}
        })
        resident.set(b,{offset,vertices,streams,release(){
          vertices?.destroy()
          for(const s of streams)s.buffer.destroy()
        }})
      }
    }
    for(const [b,gpu] of resident)if(!current.has(b)){
      gpu.release()
      resident.delete(b)
    }
  }
  function draw(pass,kind,eye,{forward,right,up},scale,aspect,perspective,debug){
    const main=kind==='main'
    if(main)stats.submitted=stats.culled=0
    for(const [batch,gpu] of resident){
      const {center,radius}=batch
      const delta=center?sub(center,eye):null
      const depth=center?dot(delta,forward):0
      const outside=(axis,slope)=>Math.abs(dot(delta,axis))>(perspective?depth*slope+radius*Math.hypot(1,slope):slope+radius)
      gpu.visible=!main||!center||((!perspective||depth+radius>0)&&!outside(right,scale*aspect)&&!outside(up,scale))
      gpu.detailed=kind==='shadow'||debug||!center||(perspective?depth-radius<85:scale<85)
      if(gpu.visible&&gpu.vertices){
        pass.setVertexBuffer(0,gpu.vertices)
        pass.draw(batch.vertices.length/13)
        if(main)stats.submitted+=batch.vertices.length/39
      }
    }
    for(const strip of [false,true]){
      pass.setPipeline(pipelines[kind+(strip?'Strip':'')])
      for(const gpu of resident.values())for(const {key,unit,buffer,count} of gpu.streams){
        if((key==='strip')!==strip)continue
        if(!gpu.visible||(!gpu.detailed&&(key==='wire'||key==='fineBox'))){
          if(main)stats.culled+=count
          continue
        }
        pass.setVertexBuffer(0,unit.buffer)
        pass.setVertexBuffer(1,buffer)
        pass.draw(unit.count,count)
        if(main)stats.submitted+=unit.count*count/3
      }
    }
  }
  return {update,draw,stats}
}
