import {instanceLayout,instanceShader,instanceRenderer} from './instancing.js'
import {metroShader,adAtlas} from './metro-shader.js'
import {materialShader,ormAtlas} from './material.js'
import {bloomShader,signAtlas} from './city-shader.js'
import { add, cross, dot, mul, norm, sub } from './geometry.js'
import { roundSides } from './scene.js'
import {metroLandSize} from './metro-bounds.js'

const shader = `
override mirror:bool=false;
struct View {
  right: vec4f,
  up: vec4f,
  forward: vec4f,
  sceneCenter: vec4f,
  lightRight: vec4f,
  lightUp: vec4f,
  lightForward: vec4f,
  lightTarget: vec4f,
  clock: vec4f,
}
struct Cut { a: vec4f, b: vec4f }
struct Building {
  frame: vec4f,
  roof: vec4f,
  shape: vec4f,
  walls: vec4f,
}
@group(0) @binding(0) var<uniform> view: View;
@group(0) @binding(1) var<storage, read> ranges: array<vec4u>;
@group(0) @binding(2) var<storage, read> cuts: array<Cut>;
@group(0) @binding(3) var<storage, read> buildings: array<Building>;
@group(1) @binding(0) var depthMap: texture_depth_2d;
@group(1) @binding(1) var shadowSampler: sampler_comparison;

struct Vertex {
  @location(0) p: vec3f,
  @location(1) n: vec3f,
  @location(2) color: vec3f,
  @location(3) uv: vec2f,
  @location(4) group: f32,
  @location(5) material: f32,
}
struct Fragment {
  @builtin(position) position: vec4f,
  @location(0) p: vec3f,
  @location(1) n: vec3f,
  @location(2) color: vec3f,
  @location(3) uv: vec2f,
  @location(4) @interpolate(flat) group: u32,
  @location(5) @interpolate(flat) material: u32,
}
fn lightPosition(p: vec3f) -> vec3f {
  let d=p-view.lightTarget.xyz;
  return vec3f(dot(d,view.lightRight.xyz),dot(d,view.lightUp.xyz),0.5+dot(d,view.lightForward.xyz));
}
fn attributes(v: Vertex) -> Fragment {
  return Fragment(vec4f(0),v.p,v.n,v.color,v.uv,u32(v.group),u32(v.material));
}
@vertex fn sceneVertex(v: Vertex) -> Fragment {return projectScene(v);}
fn projectScene(v: Vertex)->Fragment {
  var out=attributes(v);
  let d=v.p*select(vec3f(1),vec3f(1,-1,1),mirror)-view.sceneCenter.xyz;
  out.position=vec4f(dot(d,view.right.xyz),dot(d,view.up.xyz),0.5+dot(d,view.forward.xyz),1.0);
  if (view.sceneCenter.w>0.) {
    let z=dot(d,view.forward.xyz);
    let far=select(320.,1200.,view.clock.y==10.);
    let near=view.forward.w;
    out.position=vec4f(out.position.xy,(z-near)*far/(far-near),z);
  }
  return out;
}
@vertex fn shadowVertex(v: Vertex) -> Fragment {return projectShadow(v);}
fn projectShadow(v: Vertex)->Fragment {
  var out=attributes(v);
  out.position=vec4f(lightPosition(v.p),1.0);
  return out;
}
fn localPoint(b: Building, world: vec2f) -> vec2f {
  let d=world-b.frame.xy;
  let axis=b.roof.xy;
  return vec2f(dot(d,axis),dot(d,vec2f(-axis.y,axis.x)));
}
fn radius(p: vec2f) -> f32 {
  if (dot(p,p)<0.0000001) { return 0.0; }
  let step=6.28318530718/${roundSides}.0;
  let angle=(floor(atan2(p.y,p.x)/step)+0.5)*step;
  return dot(p,vec2f(cos(angle),sin(angle)))/cos(step*0.5);
}
fn contains(b: Building, p: vec2f, extent: vec2f) -> bool {
  if (b.shape.z>0.0) { return radius(p)<=extent.x; }
  return all(abs(p)<=extent);
}
fn slope(run: f32) -> f32 {
  let v=min(1.0,run);
  let lo=floor(v*6.0)/6.0;
  return run+0.68*(lo*(1.0-lo)+(v-lo)*(1.0-lo*2.0-1.0/6.0));
}
fn coveringHeight(b: Building, p: vec2f) -> f32 {
  let kind=u32(b.shape.y)&3u;
  var run=abs(p.y)/b.frame.w;
  if (kind==2u) { run=radius(p)/b.frame.z; }
  if (kind==3u) { run=max(run,abs(p.x)/b.frame.z); }
  if (b.shape.y>=4.0) {
    let wall=b.walls.x/b.frame.z;
    return b.roof.z-b.roof.w*wall*slope(run)/slope(wall);
  }
  return b.roof.z-b.roof.w*run;
}
fn buildingCut(f: Fragment, range: vec4u, kind: f32, other: Building) -> bool {
  let p=localPoint(other,f.p.xz);
  let wallInset=select(0.0,0.012,kind==3.0);
  let inSolidFootprint=contains(other,p,other.walls.xy-vec2f(wallInset));
  let gallery=other.shape.w;
  let inGallery=gallery>0.0 && f.p.y>other.walls.w && f.p.y<other.walls.w+gallery;
  let inSolid=inSolidFootprint && f.p.y>=other.walls.z && !inGallery;
  let otherY=coveringHeight(other,p);
  if (kind==3.0 || other.shape.y==0.0 || range.w!=0u) {
    return inSolid && f.p.y<otherY-0.002;
  }

  let owner=buildings[range.z];
  let ownY=coveringHeight(owner,localPoint(owner,f.p.xz));
  let otherRank=round(otherY*1000.0);
  let ownRank=round(ownY*1000.0);
  let duplicate=otherRank==ownRank && other.shape.x<owner.shape.x &&
    contains(other,p,other.frame.zw);
  return (inSolid && otherRank>ownRank) || duplicate;
}
fn excluded(f: Fragment) -> bool {
  if((f.material & 64u)!=0u){
    let q=f.uv*vec2f(8.,9.);
    let id=floor(q);
    let leaf=fract(q)-.5;
    let v=leaf.y+.57*leaf.x;
    let t=fract(dot(id,vec2f(.3421,.1536)));
    return dot(f.uv,f.uv)>.56+t*.5 || dot(leaf,leaf)+v*v>.18+t*.27;
  }
  if((f.material & 32u)!=0u){
    let lattice=abs(fract(vec2f(f.uv.x+f.uv.y,f.uv.x-f.uv.y)*5.8)-.5);
    return min(lattice.x,lattice.y)>.042;
  }
  let range=ranges[f.group];
  for (var i=0u; i<range.y; i++) {
    let cut=cuts[range.x+i];
    let shape=cut.a;
    if (shape.x==7. || shape.x==8.) {
      let edge=cut.b.xy-shape.yz;
      let t=clamp(dot(f.p.xz-shape.yz,edge)/max(.00001,dot(edge,edge)),0.,1.);
      let h=f.p.y-mix(shape.w,cut.b.z,t);
      if (h>=-1.4 && h<=select(5.6,4.75,shape.x==7.) && distance(f.p.xz,shape.yz+t*edge)<cut.b.w){return true;}
      continue;
    }
    if (shape.x==9. || shape.x==10.) {
      let v=f.p.xz-shape.yz;
      let a=vec2f(cos(shape.w),sin(shape.w));
      let xy=abs(vec2f(dot(v,a),dot(v,vec2f(-a.y,a.x))));
      if(f.p.y<cut.b.z||f.p.y>cut.b.w||select(any(xy>cut.b.xy),length(v)>cut.b.x,shape.x==10.)){return true;}
      continue;
    }
    if (shape.x==6.) {
      if (distance(f.p.xz,shape.yz)<shape.w) { return true; }
      continue;
    }
    if (shape.x==4.0) {
      let d=f.uv-shape.yz;
      let axis=cut.b.yz;
      if (abs(dot(d,axis))<=shape.w && abs(dot(d,vec2f(-axis.y,axis.x)))<=cut.b.x) { return true; }
      continue;
    }
    if (shape.x==2.0 || shape.x==3.0) {
      if (buildingCut(f,range,shape.x,buildings[u32(shape.y)])) { return true; }
      continue;
    }
    let delta=f.uv-shape.yz;
    if (abs(delta.x)>shape.w) { continue; }
    if (shape.x==5.0) {
      let x=abs(delta.x)/shape.w;
      let arch=sqrt(max(0.0,1.0-(x*x+x)*0.5));
      if (delta.y>=0.0 && delta.y<=cut.b.x+cut.b.y*arch) { return true; }
    } else if (shape.x==1.0) {
      let x=delta.x/shape.w;
      if (delta.y>=0.0 && delta.y<=cut.b.x+cut.b.y*sqrt(max(0.0,1.0-x*x))) { return true; }
    } else if (abs(delta.y)<=cut.b.x) { return true; }
  }
  return false;
}
@fragment fn shadowFragment(f: Fragment) {
  if ((view.clock.z>0. && f.p.y>view.clock.z)||excluded(f)) { discard; }
}
fn hash(p: vec2f) -> f32 {
  return fract(sin(dot(p,vec2f(127.1,311.7)))*43758.5453);
}
fn noise(p: vec2f) -> f32 {
  let k=floor(p);
  let f=fract(p);
  let s=f*f*(3.0-2.0*f);
  return mix(mix(hash(k),hash(k+vec2f(1,0)),s.x),mix(hash(k+vec2f(0,1)),hash(k+vec2f(1,1)),s.x),s.y);
}
`

const surfaceShader=shader+instanceShader+materialShader+metroShader+`
@fragment fn sceneFragment(f: Fragment, @builtin(front_facing) front: bool) -> @location(0) vec4f {
  if ((view.clock.z>0. && f.p.y>view.clock.z)||excluded(f)) { discard; }
  let normal=normalize(f.n);
  let n=select(-normal,normal,front!=mirror);
  let sun=normalize(-view.lightForward.xyz);
  let l=lightPosition(f.p+n*0.038);
  let shadow=textureSampleCompare(depthMap,shadowSampler,l.xy*vec2f(0.5,-0.5)+0.5,l.z-0.0007);
  let s=select(1.0,shadow,all(abs(l.xy)<vec2f(0.99)));
  if (view.clock.y==10.) {return metroSurface(f,n,s);}
  let grain=hash(floor(f.p.xz*150.0+f.p.y*81.5));
  var col=f.color;
  switch (f.material & 15u) {
    case 1u: {
      let meadow=noise(f.p.xz*0.25)*0.14+noise(f.p.xz*3.0)*0.11;
      col=mix(col*0.89,col*1.1+vec3f(0.07,0.065,0.0),meadow*3.4);
    }
    case 2u: {
      let row=floor(f.uv.y*3.3);
      let p=vec2f(f.uv.x*2.3+fract(row*0.5)*0.5,f.uv.y*3.3);
      let cell=fract(p);
      let seam=smoothstep(0.018,0.057,min(min(cell.x,1.0-cell.x),min(cell.y,1.0-cell.y)));
      col=mix(col*0.55,col*(0.84+0.28*hash(floor(p))),seam);
    }
    case 3u: {
      let row=floor(f.uv.y*3.9);
      let p=vec2f(f.uv.x*3.75+fract(row*0.5)*0.5,f.uv.y*3.9);
      let cell=fract(p);
      let joint=min(cell.x,1.0-cell.x);
      let tile=smoothstep(0.012,0.08,joint)*smoothstep(0.012,0.13,cell.y);
      col=mix(col*0.58,col*(0.89+0.26*hash(floor(p))+0.13*sin(cell.x*3.14159)),tile);
    }
    case 4u: {
      let t=view.clock.x;
      let wave=sin(f.p.x*3.3+f.p.z*5.0+t*0.75+noise(f.p.xz*0.85)*6.0);
      let ripple=pow(max(0.0,wave),10.0)*smoothstep(0.36,0.8,noise(f.p.xz*0.91));
      col=mix(col*0.75,col*1.14,noise(f.p.xz*0.63));
      col+=vec3f(0.28,0.36,0.31)*ripple;
    }
    case 5u: {
      col*=0.91+0.17*noise(f.p.xz*15.0);
    }
    case 6u: {
      col*=0.94+0.10*noise(f.p.xz*3.6+f.p.y*4.0);
    }
    case 7u: {
      let plank=floor(f.uv.x*9.0);
      let seam=smoothstep(0.012,0.065,min(fract(f.uv.x*9.0),1.0-fract(f.uv.x*9.0)));
      let grain=noise(f.uv*vec2f(32.0,3.0));
      col*=mix(0.52,0.9+0.2*hash(vec2f(plank,3.0))+0.1*grain,seam);
    }
    case 8u: {
      let roof=buildings[ranges[f.group].z];
      let down=clamp((roof.roof.z-f.p.y)/roof.roof.w,0.0,1.0);
      let row=floor(down*roof.roof.w*4.3);
      var horizontal=f.uv.x;
      if (roof.shape.z>0.0) {
        let count=max(6.0,round((row+1.0)*3.1));
        horizontal=atan2(f.uv.y,f.uv.x)*count/6.28318530718/4.2;
      } else if (abs(f.uv.x)>abs(f.uv.y)) {
        horizontal=f.uv.y;
      }
      let grid=vec2f(horizontal*4.2+fract(row*0.5)*0.5,down*roof.roof.w*4.3);
      let cell=fract(grid);
      let tile=smoothstep(0.012,0.08,min(cell.x,1.0-cell.x))*smoothstep(0.02,0.14,cell.y);
      col=mix(col*0.54,col*(0.86+0.25*hash(floor(grid))+0.12*sin(cell.x*3.14159)),tile);
    }
    case 9u: {
      let uv=f.uv*vec2f(3.6,2.55);
      let pane=abs(fract(vec2f(uv.x+uv.y,uv.x-uv.y))-0.5);
      let lead=smoothstep(0.025,0.095,min(pane.x,pane.y));
      let glow=0.52+0.48*smoothstep(0.0,1.0,f.uv.y);
      col=mix(vec3f(0.20,0.19,0.20),col*glow+vec3f(0.17,0.12,0.1),lead);
    }
    default: {}
  }
  if (f.material>=16u) {
    col=mix(col,vec3f(0.65,0.87,0.73),0.43);
  }
  let orm=ormAt(f.p,n,f.material&15u,false);
  if(view.lightUp.w>0.){return ormColor(orm);}
  let v=select(-normalize(view.forward.xyz),normalize(view.sceneCenter.xyz-f.p),view.sceneCenter.w>0.);
  let sky=vec3f(.48,.54,.58)*(.91+.24*n.y);
  let key=vec3f(2.8,2.32,1.74)*s;
  let lit=sqrt(illuminate(col*col,orm,n,v,sun,sky,key));
  return vec4f(clamp(lit+(grain-0.5)*0.028,vec3f(0),vec3f(1)),1.0);
}
`

const layout = [{
  arrayStride:52,
  attributes:[
    {shaderLocation:0,offset:0,format:'float32x3'},
    {shaderLocation:1,offset:12,format:'float32x3'},
    {shaderLocation:2,offset:24,format:'float32x3'},
    {shaderLocation:3,offset:36,format:'float32x2'},
    {shaderLocation:4,offset:44,format:'float32'},
    {shaderLocation:5,offset:48,format:'float32'}
  ]
}]

export const cameraDefaults = {yaw:0.43,pitch:0.59,scale:22,target:[0,0.6,0]}

export function axes(camera) {
  const {yaw,pitch}=camera
  const forward=[-Math.sin(yaw)*Math.cos(pitch),-Math.sin(pitch),-Math.cos(yaw)*Math.cos(pitch)]
  const right=norm(cross(forward,[0,1,0]))
  return {forward,right,up:cross(right,forward)}
}

export const lens=.625

export function cameraEye(camera) {
  return camera.eye??sub(camera.target,mul(axes(camera).forward,camera.scale/lens))
}

export function screenRay(canvas,camera,x,y) {
  const rect=canvas.getBoundingClientRect()
  const {right,up,forward}=axes(camera)
  const dx=(2*(x-rect.left)/rect.width-1)*camera.scale*rect.width/rect.height
  const dy=(1-2*(y-rect.top)/rect.height)*camera.scale
  const start=add(camera.target,add(mul(right,dx),mul(up,dy)))
  if (camera.perspective) return {origin:cameraEye(camera),dir:norm(add(forward,mul(sub(start,camera.target),lens/camera.scale)))}
  return {origin:sub(start,mul(forward,orthographicDepth(camera)/2)),dir:forward}
}

const orthographicDepth=camera=>camera.orthographicDepth??320

export function project(canvas,camera,p) {
  const rect=canvas.getBoundingClientRect(), {right,up,forward}=axes(camera)
  const d=sub(p,camera.perspective?cameraEye(camera):camera.target)
  const scale=camera.perspective?dot(forward,d)*lens:camera.scale
  if (scale<.025) return [-10000,-10000]
  return [rect.width/2+dot(d,right)*rect.height/(2*scale),rect.height/2-dot(d,up)*rect.height/(2*scale)]
}

export async function createRenderer(canvas,onError) {
  if (!navigator.gpu) throw new Error('WebGPU is unavailable in this browser. Open the demo on localhost in a WebGPU-enabled browser.')
  const adapter=await navigator.gpu.requestAdapter()
  if (!adapter) throw new Error('This browser could not initialize a WebGPU adapter.')
  const device=await adapter.requestDevice()
  device.lost.then(info=>onError(new Error(info.message || 'The WebGPU device was lost.')))
  device.addEventListener('uncapturederror',e=>onError(e.error))
  const context=canvas.getContext('webgpu')
  const format=navigator.gpu.getPreferredCanvasFormat()
  context.configure({device,format,alphaMode:'premultiplied'})
  const module=device.createShaderModule({code:surfaceShader})
  const diagnostics=await module.getCompilationInfo()
  const errors=diagnostics.messages.filter(m=>m.type==='error')
  if (errors.length) throw new Error(errors.map(m=>`Line ${m.lineNum}: ${m.message}`).join('\n'))

  const dataLayout=device.createBindGroupLayout({entries:[
    {binding:0,visibility:GPUShaderStage.VERTEX|GPUShaderStage.FRAGMENT,buffer:{type:'uniform'}},
    {binding:1,visibility:GPUShaderStage.FRAGMENT,buffer:{type:'read-only-storage'}},
    {binding:2,visibility:GPUShaderStage.FRAGMENT,buffer:{type:'read-only-storage'}},
    {binding:3,visibility:GPUShaderStage.FRAGMENT,buffer:{type:'read-only-storage'}},
    {binding:4,visibility:GPUShaderStage.FRAGMENT,buffer:{type:'read-only-storage'}}
  ]})
  const shadowLayout=device.createBindGroupLayout({entries:[
    {binding:0,visibility:GPUShaderStage.FRAGMENT,texture:{sampleType:'depth'}},
    {binding:1,visibility:GPUShaderStage.FRAGMENT,sampler:{type:'comparison'}},
    {binding:2,visibility:GPUShaderStage.FRAGMENT,texture:{sampleType:'float'}},
    {binding:3,visibility:GPUShaderStage.FRAGMENT,texture:{sampleType:'float'}},
    {binding:4,visibility:GPUShaderStage.FRAGMENT,texture:{sampleType:'float'}},
    {binding:5,visibility:GPUShaderStage.FRAGMENT,sampler:{type:'filtering'}},
    {binding:6,visibility:GPUShaderStage.FRAGMENT,texture:{sampleType:'float'}},
    {binding:7,visibility:GPUShaderStage.FRAGMENT,texture:{sampleType:'float'}}
  ]})
  const shadowMap=device.createTexture({
    size:[2048,2048],format:'depth32float',
    usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.TEXTURE_BINDING
  }).createView()
  const land=device.createTexture({size:[metroLandSize,metroLandSize],format:'rgba8unorm',usage:GPUTextureUsage.TEXTURE_BINDING|GPUTextureUsage.COPY_DST})
  let landData
  const textures=[
    {binding:7,resource:land.createView()},
    {binding:0,resource:shadowMap},
    {binding:1,resource:device.createSampler({compare:'less-equal',minFilter:'linear',magFilter:'linear'})},
    {binding:2,resource:signAtlas(device)},
    {binding:3,resource:ormAtlas(device)},
    {binding:6,resource:await adAtlas(device)},
    {binding:5,resource:device.createSampler({magFilter:'linear',minFilter:'linear',mipmapFilter:'linear',maxAnisotropy:4})}
  ]
  const bindShadow=resource=>device.createBindGroup({layout:shadowLayout,entries:[...textures,{binding:4,resource}]})
  const shadowGroup=bindShadow(textures.find(t=>t.binding===2).resource)
  const uniform=device.createBuffer({size:144,usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST})
  const depthStencil={format:'depth32float',depthWriteEnabled:true,depthCompare:'less'}
  const common={primitive:{topology:'triangle-list'},depthStencil}
  const [mainPipeline,shadowPipeline]=await Promise.all([
    device.createRenderPipelineAsync({...common,
      layout:device.createPipelineLayout({bindGroupLayouts:[dataLayout,shadowLayout]}),
      vertex:{module,entryPoint:'sceneVertex',buffers:layout},
      fragment:{module,entryPoint:'sceneFragment',targets:[{format}]},
      multisample:{count:4}
    }),
    device.createRenderPipelineAsync({...common,
      layout:device.createPipelineLayout({bindGroupLayouts:[dataLayout]}),
      vertex:{module,entryPoint:'shadowVertex',buffers:layout},
      fragment:{module,entryPoint:'shadowFragment',targets:[]}
    })
  ])
  const reflectionPipeline=await device.createRenderPipelineAsync({...common,
    layout:device.createPipelineLayout({bindGroupLayouts:[dataLayout,shadowLayout]}),
    vertex:{module,entryPoint:'sceneVertex',buffers:layout,constants:{mirror:true}},
    fragment:{module,entryPoint:'sceneFragment',targets:[{format}],constants:{mirror:true}}
  })
  const instances={}
  for(const kind of ['main','mirror','shadow'])for(const strip of [false,true]){
    const shadow=kind==='shadow',constants={mirror:kind==='mirror'}
    instances[kind+(strip?'Strip':'')]=device.createRenderPipelineAsync({...common,
      layout:device.createPipelineLayout({bindGroupLayouts:shadow?[dataLayout]:[dataLayout,shadowLayout]}),
      vertex:{module,entryPoint:(strip?'strip':'instance')+(shadow?'Shadow':'Vertex'),buffers:[...layout,instanceLayout(strip)],constants},
      fragment:{module,entryPoint:shadow?'shadowFragment':'sceneFragment',targets:shadow?[]:[{format}],constants},
      multisample:{count:kind==='main'?4:1}
    })
  }
  await Promise.all(Object.keys(instances).map(async key=>{instances[key]=await instances[key]}))
  const batches=instanceRenderer(device,instances)
  let mirrorImage,mirrorDepth,mirrorGroup
  const bloom=device.createShaderModule({code:bloomShader})
  const compose=await device.createRenderPipelineAsync({layout:'auto',
    vertex:{module:bloom,entryPoint:'vs'},fragment:{module:bloom,entryPoint:'fs',targets:[{format}]}})
  const sampler=device.createSampler({minFilter:'linear',magFilter:'linear'})
  let nightImage,nightGroup
  const sun=axes({yaw:-0.78,pitch:0.90}),afternoon=axes({yaw:-.21,pitch:.93})
  const buffers={},sources={},emptyLights=new Float32Array(4)
  let group,count=0,depth,aa,dirty=true,lastSection=0
  function upload(key,data,usage) {
    if(sources[key]===data)return
    const previous=sources[key]
    sources[key]=data
    if(key==='lights'&&previous?.length===data.length){
      for(let i=0;i<data.length;){
        if(data[i]===previous[i]){i++;continue}
        const start=Math.floor(i/80)*80
        let end=start+80
        i=end
        while(i<data.length&&i-end<160){
          if(data[i]===previous[i])i++
          else i=end=(Math.floor(i/80)+1)*80
        }
        device.queue.writeBuffer(buffers[key],start*4,data,start,end-start)
        batches.stats.uploaded+=(end-start)*4
      }
      return
    }
    batches.stats.uploaded+=data.byteLength
    if (!buffers[key] || buffers[key].size<data.byteLength) {
      const old=buffers[key]
      buffers[key]=device.createBuffer({
        size:Math.max(16,2**Math.ceil(Math.log2(data.byteLength))),
        usage:usage|GPUBufferUsage.COPY_DST
      })
      if (old) device.queue.onSubmittedWorkDone().then(()=>old.destroy())
    }
    if (data.length) device.queue.writeBuffer(buffers[key],0,data)
  }

  return {
    stats:batches.stats,
    update(mesh) {
      batches.update(mesh.batches)
      const pixels=mesh.derived?.landMap
      if(pixels&&pixels!==landData){
        if(!landData||pixels.some((v,i)=>v!==landData[i])){
          device.queue.writeTexture({texture:land},pixels,{bytesPerRow:metroLandSize*4},[metroLandSize,metroLandSize])
          batches.stats.uploaded+=pixels.byteLength
        }
        landData=pixels
      }
      upload('lights',mesh.lights??emptyLights,GPUBufferUsage.STORAGE)
      upload('vertices',mesh.vertices,GPUBufferUsage.VERTEX)
      upload('ranges',mesh.ranges,GPUBufferUsage.STORAGE)
      upload('zones',mesh.zones,GPUBufferUsage.STORAGE)
      upload('buildings',mesh.buildings,GPUBufferUsage.STORAGE)
      if(mesh.stats.rebuilt.length)dirty=true
      if(!batches.stats.uploaded)return
      group=device.createBindGroup({layout:dataLayout,entries:[
        {binding:0,resource:{buffer:uniform}},
        {binding:1,resource:{buffer:buffers.ranges}},
        {binding:2,resource:{buffer:buffers.zones}},
        {binding:3,resource:{buffer:buffers.buildings}},
        {binding:4,resource:{buffer:buffers.lights}}
      ]})
      count=mesh.vertices.length/13
      dirty=true
    },
    draw(camera,time,season=0,section=0,wetness=1,daylight=1,edit=false,debug=0) {
      if (!count) return
      const ratio=Math.min(window.devicePixelRatio || 1,1.75)
      const w=Math.max(1,Math.round(canvas.clientWidth*ratio))
      const h=Math.max(1,Math.round(canvas.clientHeight*ratio))
      if (!depth || w!==canvas.width || h!==canvas.height) {
        canvas.width=w
        canvas.height=h
        const old=[depth,aa,nightImage,mirrorImage,mirrorDepth].filter(Boolean)
        nightImage=mirrorImage=null
        if (old.length) device.queue.onSubmittedWorkDone().then(()=>old.forEach(x=>x.destroy()))
        const attachments={size:[w,h],sampleCount:4,usage:GPUTextureUsage.RENDER_ATTACHMENT}
        depth=device.createTexture({...attachments,format:'depth32float'})
        aa=device.createTexture({...attachments,format})
      }
      const postProcess=season===10
      const metro=season===10,light=metro?afternoon:sun
      const reflect=metro&&!debug&&wetness>0&&camera.pitch<1.35
      if (reflect&&!mirrorImage) {
        const size=[Math.ceil(w*.59),Math.ceil(h*.59)]
        mirrorImage=device.createTexture({size,format,usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.TEXTURE_BINDING})
        mirrorDepth=device.createTexture({size,format:'depth32float',usage:GPUTextureUsage.RENDER_ATTACHMENT})
        mirrorGroup=bindShadow(mirrorImage.createView())
      }
      if (postProcess&&!nightImage) {
        nightImage=device.createTexture({size:[w,h],format,usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.TEXTURE_BINDING})
        nightGroup=device.createBindGroup({layout:compose.getBindGroupLayout(0),entries:[
          {binding:0,resource:nightImage.createView()},{binding:1,resource:sampler},{binding:2,resource:{buffer:uniform}}]})
      }
      const a=axes(camera)
      const scale=camera.perspective?lens:camera.scale
      const near=metro&&!camera.eye?Math.max(.045,camera.scale*.006):.045
      device.queue.writeBuffer(uniform,0,new Float32Array([
        ...mul(a.right,h/w/scale),1/w,...mul(a.up,1/scale),1/h,
        ...mul(a.forward,camera.perspective?1:1/orthographicDepth(camera)),near,...(camera.perspective?cameraEye(camera):camera.target),Number(!!camera.perspective),
        ...mul(light.right,1/(metro?310:57)),Number(edit),...mul(light.up,1/(metro?335:58)),debug,...mul(light.forward,1/(metro?880:185)),0,
        0,metro?21:0,0,daylight,time,season,section,reflect?wetness:0
      ]))
      const encoder=device.createCommandEncoder()
      const drawBatches=(pass,kind)=>batches.draw(pass,kind,camera.perspective?cameraEye(camera):camera.target,a,scale,w/h,camera.perspective,debug)
      if (dirty||lastSection!==section) {
        lastSection=section
        const pass=encoder.beginRenderPass({colorAttachments:[],depthStencilAttachment:{
          view:shadowMap,depthClearValue:1,depthLoadOp:'clear',depthStoreOp:'store'
        }})
        pass.setPipeline(shadowPipeline)
        pass.setBindGroup(0,group)
        pass.setVertexBuffer(0,buffers.vertices)
        pass.draw(count)
        drawBatches(pass,'shadow')
        pass.end()
        dirty=false
      }
      if (reflect) {
        const reflection=encoder.beginRenderPass({colorAttachments:[{
          view:mirrorImage.createView(),clearValue:[.075,.125,.19,1],loadOp:'clear',storeOp:'store'
        }],depthStencilAttachment:{view:mirrorDepth.createView(),depthClearValue:1,depthLoadOp:'clear',depthStoreOp:'discard'}})
        reflection.setPipeline(reflectionPipeline)
        reflection.setBindGroup(0,group)
        reflection.setBindGroup(1,shadowGroup)
        reflection.setVertexBuffer(0,buffers.vertices)
        reflection.draw(count-6,1,6)
        drawBatches(reflection,'mirror')
        reflection.end()
      }
      const pass=encoder.beginRenderPass({colorAttachments:[{
        view:aa.createView(),resolveTarget:(postProcess?nightImage:context.getCurrentTexture()).createView(),
        clearValue:[0,0,0,0],loadOp:'clear',storeOp:'discard'
      }],depthStencilAttachment:{
        view:depth.createView(),depthClearValue:1,depthLoadOp:'clear',depthStoreOp:'discard'
      }})
      pass.setPipeline(mainPipeline)
      pass.setBindGroup(0,group)
      pass.setBindGroup(1,reflect?mirrorGroup:shadowGroup)
      pass.setVertexBuffer(0,buffers.vertices)
      pass.draw(count)
      drawBatches(pass,'main')
      batches.stats.submitted+=count/3
      pass.end()
      if (postProcess) {
        const post=encoder.beginRenderPass({colorAttachments:[{view:context.getCurrentTexture().createView(),loadOp:'clear',storeOp:'store'}]})
        post.setPipeline(compose)
        post.setBindGroup(0,nightGroup)
        post.draw(3)
        post.end()
      }
      device.queue.submit([encoder.finish()])
    }
  }
}
