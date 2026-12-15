import {point3,add,mul,sub,dot,nearest} from './geometry.js'
import {centroid} from './primitives.js'
import {outline,roofHeight} from './surfaces.js'
import {axes,cameraEye,lens} from './render.js'

const $=id=>document.getElementById(id)
const green='#71ff9a',gold='#ffcd50',blue='#50deff',red='#ff4b67'
const size=n=>n>1048576?(n/1048576).toFixed(2)+' MiB':Math.ceil(n/1024)+' KiB'
const title={context:'Automatic gap',court:'Residential court',terrace:'Retail terrace',greenbelt:'Green verge',alley:'Service alley',garden:'Pocket park',yard:'Vacant lot',underpass:'Underpass',railside:'Rail yard',plaza:'Plaza',park:'Park'}
function overlay(map,camera,model,mode,zone,selection,slice){
  const ctx=map.getContext('2d'),d=model.derived
  const {width:w,height:h}=map
  ctx.clearRect(0,0,w,h)
  const {right,up,forward}=axes(camera)
  const origin=camera.perspective?cameraEye(camera):camera.target
  function project(p,y){
    const v=sub(point3(p,y),origin)
    const k=camera.perspective?lens*dot(v,forward):camera.scale
    return k>.02?[w/2+h*dot(v,right)/(2*k),h/2-h*dot(v,up)/(2*k)]:null
  }
  function line(points,y,color,closed=false,weight=1.6){
    const path=points.map(p=>project(p,y))
    if(!path.length||path.some(p=>!p))return
    ctx.beginPath()
    ctx.moveTo(...path[0])
    for(const p of path.slice(1))ctx.lineTo(...p)
    if(closed){
      ctx.closePath()
      ctx.fillStyle=color+'38'
      ctx.fill()
    }
    ctx.strokeStyle=color
    ctx.lineWidth=weight
    ctx.stroke()
  }
  function pin(p,y,color,r=3){
    const q=project(p,y)
    if(!q)return
    ctx.beginPath()
    ctx.arc(...q,r,0,Math.PI*2)
    ctx.strokeStyle='#11192e'
    ctx.fillStyle=color
    ctx.lineWidth=1.3
    ctx.fill()
    ctx.stroke()
  }
  const match=r=>zone?r.id===zone.id:!selection||r.owners.includes(selection)
  if(d.space){
    if(mode==='links'&&!zone)for(const edge of d.relations){
      if(selection&&edge.from!==selection&&edge.to!==selection)continue
      pin(edge.p,edge.y,blue,4)
      if(edge.kind==='bridge'){
        const bridge=d.links.find(l=>l.p===edge.p)
        line([bridge.p0,bridge.p1],bridge.y,blue,false,3)
      }
    }
    if(mode==='volume')for(const r of d.space.records){
      if(slice&&r.low>slice)continue
      if(zone&&!r.owners.some(id=>zone.owners.includes(id)))continue
      if(selection&&!r.owners.includes(selection))continue
      const color=r.low>0?gold:blue
      line(r.poly,Math.max(0,r.low),color,true)
      const top=slice?Math.min(slice,r.high):r.high
      if(top>1){
        line(r.poly,top,color,true,1)
        for(const p of r.poly.filter((_,i)=>i%2===0)){
          const a=project(p,Math.max(0,r.low)),b=project(p,top)
          if(a&&b){ctx.beginPath();ctx.moveTo(...a);ctx.lineTo(...b);ctx.stroke()}
        }
      }
    }
    if(zone?.kind==='context')line(zone.poly,.26,gold,true)
    if(mode==='reject'||zone?.why)for(const r of d.rejected.filter(match))line(r.poly,.25,red,true)
    for(const r of d.places.filter(match)){
      const p=centroid(r.poly)
      for(const edge of r.boundary)line(edge,.24,green,false,2.2)
      if(mode==='links'){
        ctx.setLineDash([5,4])
        for(const id of r.owners){
          const b=d.blocks.find(b=>b.o.id===id)
          const route=d.routes.find(r=>r.id===id)
          const target=b?.p??(route?nearest(p,route.points).p:null)
          if(target){line([p,target],.29,blue);pin(target,.29,blue)}
        }
        ctx.setLineDash([])
        if(r.path)line(r.path,.3,gold,false,3)
        for(const q of r.sockets??[])pin(q,.3,gold,4)
      }
      for(const t of mode==='reject'?r.rejected:r.items)pin(t.p,.32,mode==='reject'?red:green)
    }
  }else{
    for(const h of d.houses){
      if(selection&&h.id!==selection)continue
      const loop=outline(h,h.w/2,h.d/2)
      line(loop,h.y,blue,true)
      if(mode==='volume')line(loop,h.y+h.h,gold,true)
    }
    for(const {a,b,contour} of d.joins){
      if(selection&&selection!==a.id&&selection!==b.id)continue
      for(const [p,q] of contour){
        const u=project(p,roofHeight(a,p)),v=project(q,roofHeight(a,q))
        if(!u||!v)continue
        ctx.strokeStyle=red
        ctx.lineWidth=3
        ctx.beginPath()
        ctx.moveTo(...u)
        ctx.lineTo(...v)
        ctx.stroke()
      }
    }
    for(const s of d.strokes)if(!selection||selection===s.id)line(s.points,.14,green)
    for(const o of d.openings){
      if(selection&&selection!==o.h.id&&!o.sources.includes(selection))continue
      const u=mul(o.f.dir,o.w/2)
      line([sub(o.p,u),add(o.p,u)],o.y+.13,gold,false,4)
      pin(o.p,o.y+.13,gold)
    }
    if(mode==='links')for(const e of model.events)if(!selection||e.owner===selection)pin(e.p,e.y,green)
  }
}

export function inspector(canvas,override,focus){
  const view=$('debug-view'),map=$('debug-map'),picker=$('zone'),mode=$('override')
  const channel=()=>Number(view.value)||0
  let last,stamp,regions=[],selected,metrics=''
  const current=()=>regions.find(r=>r.id===picker.value)
  picker.onchange=()=>{
    if(current())focus(centroid(current().poly))
  }
  mode.onchange=()=>{
    const [,a,b]=picker.value.split('/')
    override(+a,+b,mode.value)
  }
  function draw(active,model,camera,gpu,scene,id){
    if(!active){map.hidden=true;last=null;return}
    const {stats:s,derived:d}=model
    const city=!!d.space
    const slice=Number($('slice').value)
    const key=[view.value,slice,canvas.clientWidth,canvas.clientHeight,JSON.stringify(camera),id,picker.value].join('|')
    if(last!==model||key!==stamp){
      const reset=!!last?.derived?.space!==city||selected!==id
      stamp=key
      selected=id
      const show=!channel()&&view.value!=='stats'
      map.hidden=!show
      $('regions').hidden=!city||!show
      view.querySelector('[value=reject]').disabled=!city
      if(!city&&view.value==='reject')view.value='links'
      const text={
        links:city?'Green marks usable ground and fittings. Blue marks transit contacts. Dashes lead to related objects. Gold paths join the access points.':'Blue outlines buildings. Green marks splines and rule events. Gold marks openings. Red traces roof intersections.',
        volume:city?'Blue marks ground reservations and gold marks elevated clearances. Green outlines usable land. Select an object to isolate its claims.':'Blue marks the footprint, gold the top of each wall and the openings.',
        reject:'Red marks rejected ground and fittings. Choose a space to inspect the reasons.',
        stats:'Build time includes rule evaluation and mesh generation. Upload counts changed buffers and the ground map. Draw counts cover the main pass.',
        1:'Red shows occlusion, green shows roughness and blue shows metalness.',
        2:'White receives full ambient light.',3:'White is rough. Dark surfaces are glossy.',4:'White is metallic. Black is dielectric.'
      }
      $('legend').textContent=text[view.value]
      $('slice').max=city?260:46
      if(city){
        regions=[...d.places,...d.rejected,...d.pairChoices].filter(r=>!id||r.owners.includes(id))
        const choices=regions.map(r=>[r.id,(r.why?'× ':'')+title[r.kind]+' · '+r.id.split('/').slice(1).join(' / ')])
        const list=JSON.stringify(choices)
        if(picker.dataset.list!==list||reset){
          const before=picker.value
          picker.dataset.list=list
          picker.replaceChildren(new Option(id?'All related spaces':'All spaces',''),...choices.map(([value,name])=>new Option(name,value)))
          if(!reset&&regions.some(t=>t.id===before))picker.value=before
        }
        const zone=current()
        $('override-label').hidden=!zone?.id.startsWith('gap/')
        if(zone){
          const [a,b]=zone.owners
          mode.value=scene.find(o=>o.id===a)?.spaces?.[b]??'auto'
          const failures={}
          for(const r of zone.rejected??[])failures[r.why]=(failures[r.why]??0)+1
          const dependencies=d.edges.filter(e=>e.to===zone.id)
          const sources=dependencies.filter(e=>e.kind==='source').map(e=>e.from)
          const causes=dependencies.filter(e=>e.kind==='constraint').map(e=>e.from)
          const info=['Sources '+(sources.length?sources:zone.owners).join(', ')]
          if(causes.length)info.push('Constraints '+causes.join(', '))
          if(zone.kind==='context')info.push('Uses follow nearby infrastructure and buildings')
          else if(zone.why)info.push(zone.why)
          else info.push(Math.round(zone.size)+' m²',zone.items.length+' fittings',...Object.entries(failures).map(([k,v])=>k+' × '+v))
          $('relation').textContent=info.join(' · ')
        }else{
          const contacts=d.relations.filter(e=>!id||e.from===id||e.to===id)
          const counts={}
          for(const e of contacts)counts[e.kind]=(counts[e.kind]??0)+1
          $('relation').textContent=[regions.filter(r=>!r.why).length+' usable',regions.filter(r=>r.why).length+' rejected',...Object.entries(counts).map(([name,n])=>name+' × '+n)].join(' · ')
        }
      }else regions=[]
      if(show){
        map.width=canvas.clientWidth
        map.height=canvas.clientHeight
        overlay(map,camera,model,view.value,current(),id,slice)
      }
      $('invalidation').textContent=s.rebuilt.length?'Rebuilt '+s.rebuilt.slice(0,9).join(', ')+(s.rebuilt.length>9?' …':''):'All geometry reused'
      last=model
    }
    const values=[['CPU build',s.ms.toFixed(1)+' ms'],['Batches rebuilt',s.rebuilt.length+' / '+s.total],['Geometry',size(s.bytes)],['Uploaded',size(gpu.uploaded)],['Instances',s.instances],['Culled',gpu.culled],['Triangles',Math.round(gpu.submitted)]]
    const html=values.map(([label,value])=>'<div>'+label+'<b>'+value.toLocaleString()+'</b></div>').join('')
    if(metrics!==html)$('metrics').innerHTML=metrics=html
  }
  return {draw,channel}
}
