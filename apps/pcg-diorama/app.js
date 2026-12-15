import {extension} from './strokes.js'
import {isPublic} from './spaces.js'
import {inspector} from './debug.js'
import {focusMetro,streetView} from './metro-camera.js'
import {buildMetro} from './metro-mesh.js'
import {metroBounds} from './metro-bounds.js'
import {metroTools,metroRules,pickMetro,transit,building,attach,routeWidths,presetsMetro,corridor,resolveLayout,resolveMetro} from './metro.js'
import {navigation} from './navigation.js'
import {adjustable,deckAt,defaultHeight,gradeLimit,heightAt,isRoute,limits as profileLimits,pointValue,setHeight,widthAt} from './profiles.js'
import {snapBuilding} from './snapping.js'
import {barrierContains,contactRules,wallCrest,wallHeight,wallStyle} from './contacts.js'
import {studies} from './studies.js'
import {utilityLabels} from './utility.js'
import {add, atStation, clamp, closest, triangleHit, joinOffset, distance, dot, mul, nearest, point2, point3, sub} from './geometry.js'
import {architectureRules, bounds as villageBounds, changeTowerShape, derive, faceDistance, faces, flowerCenter, hasRoof, houseLocal, inside, isBuilding, isRound, resolveStroke, roofFacets, roofHeight, rules, solidAt, strokeKinds, terrainAt, toolNames} from './scene.js'
import {buildScene} from './draw-scene.js'
import {axes,cameraDefaults, createRenderer, project, screenRay} from './render.js'

const $=s=>document.querySelector(s)
const canvas=$('#view')
const toolRoot=$('#tools')
const camera=structuredClone(cameraDefaults)
const nav=navigation(canvas,camera,()=>{
  if (gesture) endGesture(false)
  setTool('select')
  select(0)
  setHover(null)
  cursor=null
  const old={plan,section,metroView}
  if(metro()&&metroEditing())metroCamera('avenue')
  plan=false
  section=0
  needsBuild=true
  return ()=>{
    plan=old.plan
    section=old.section
    metroView=old.metroView
    needsBuild=true
  }
})
const strokeTools=[...strokeKinds,'street','rail','highway','junction']
const toolInstructions={
  select:'Click to inspect. Drag selected objects to move them.',
  house:'Snap beside a path. Hold Shift for free placement. Rotate with Q and E.',
  tower:'Snap to a wall or its endpoint. Hold Shift for free placement.',
  path:'Drag to draw a path. Cross buildings, walls, fences, water, or a bank.',
  wall:'Drag across a path or river for an arch. Adjust width and height to change the stonework.',
  fence:'Drag to build a fence.',
  river:'Drag to paint a river. Cross it with a path to create a crossing.',
  terrain:'Click to raise a terrace. Adjust its height and radius in Object.',
  window:'Click a roof for a dormer, or a wall for a window. Adjacent windows merge.',
  door:'Click a wall. Upper floors add a balcony on buildings at least 4.25 m tall.',
  chimney:'Click a roof to place a chimney.',
  lantern:'Click a wall or the ground to place a lantern.',
  decor:'Click beside a wall to grow ivy.',
  flower:'Click land for flowers or water for lily pads.',
  erase:'Click an object to remove it.'
}

const iconPaths={
  brand:[[[3,12],[10,5],[16,10],[20,6],[24,12]],[[6,11],[6,20],[21,20],[21,12]],[[10,20],[10,15],[14,15],[14,20]],[[17,16],[19,16]]],
  select:[[[6,3],[18,13],[12,14],[9,20],[6,3]]],
  tower:[[[7,11],[12,3],[17,11],[7,11]],[[8,11],[8,20],[16,20],[16,11]],[[12,14],[12,17]]],
  house:[[[3,11],[12,4],[21,11]],[[6,10],[6,20],[18,20],[18,10]],[[10,20],[10,15],[14,15],[14,20]]],
  path:[[[8,21],[5,17],[6,13],[13,10],[17,7],[16,3]],[[13,21],[10,17],[11,14],[17,11],[20,7],[20,3]]],
  wall:[[[3,7],[21,7],[21,19],[3,19],[3,7]],[[3,13],[21,13]],[[9,7],[9,13]],[[15,13],[15,19]]],
  fence:[[[5,20],[5,7],[7,4],[9,7],[9,20]],[[15,20],[15,7],[17,4],[19,7],[19,20]],[[3,10],[21,10]],[[3,16],[21,16]]],
  river:[[[3,6],[7,8],[12,6],[17,8],[21,6]],[[3,12],[7,14],[12,12],[17,14],[21,12]],[[3,18],[7,20],[12,18],[17,20],[21,18]]],
  terrain:[[[2,19],[8,9],[11,13],[16,5],[22,19],[2,19]],[[13,10],[16,11],[18,9]]],
  door:[[[6,21],[6,7],[9,4],[15,4],[18,7],[18,21]],[[4,21],[20,21]],[[14,13],[14.1,13]]],
  window:[[[5,20],[5,8],[8,4],[16,4],[19,8],[19,20],[5,20]],[[5,12],[19,12]],[[12,4],[12,20]]],
  chimney:[[[7,20],[7,7],[17,7],[17,20]],[[4,7],[4,4],[20,4],[20,7],[4,7]],[[7,12],[17,12]],[[7,17],[17,17]]],
  lantern:[[[9,6],[9,4],[12,2],[15,4],[15,6]],[[7,6],[17,6],[19,9],[16,20],[8,20],[5,9],[7,6]],[[5,9],[19,9]],[[12,10],[12,17]]],
  decor:[[[7,20],[12,14],[15,8]],[[11,15],[5,14],[3,9],[7,9],[11,12]],[[14,11],[13,5],[17,3],[21,3],[20,8],[14,11]]],
  flower:[[[12,21],[12,12]],[[12,17],[18,15]],[[12,7],[9,3],[6,6],[8,10],[5,12],[8,15],[12,12],[16,15],[19,12],[16,10],[18,6],[15,3],[12,7]]],
  erase:[[[4,13],[12,5],[16,5],[21,10],[12,19],[8,19],[4,15],[4,13]],[[8,10],[16,18]],[[12,19],[21,19]]],
  undo:[[[9,5],[4,10],[9,15]],[[5,10],[14,10],[18,12],[19,16],[16,19]]],
  redo:[[[15,5],[20,10],[15,15]],[[19,10],[10,10],[6,12],[5,16],[8,19]]],
  reset:[[[19,8],[15,5],[9,5],[5,9],[5,15],[9,19],[15,19],[19,15]],[[19,4],[19,9],[14,9]]],
  orbit:[[[5,15],[4,10],[8,6],[15,5],[19,8],[19,13],[15,17],[8,18],[5,15]],[[17,4],[21,8],[17,10]]],
  plus:[[[5,12],[19,12]],[[12,5],[12,19]]],
  minus:[[[5,12],[19,12]]],
  frame:[[[4,9],[4,4],[9,4]],[[15,4],[20,4],[20,9]],[[20,15],[20,20],[15,20]],[[9,20],[4,20],[4,15]],[[12,12],[12.1,12]]],
  arrow:[[[6,18],[18,6]],[[10,6],[18,6],[18,14]]]
}
Object.assign(iconPaths,{district:[[[3,3],[10,3],[10,10],[3,10],[3,3]],[[14,3],[21,3],[21,10],[14,10],[14,3]],[[3,14],[10,14],[10,21],[3,21],[3,14]],[[14,14],[21,14],[21,21],[14,21],[14,14]]],
  rail:[[[8,3],[5,21]],[[16,3],[19,21]],[[5,7],[19,7]],[[4,12],[20,12]],[[3,17],[21,17]]],
  junction:[[[5,3],[5,21]],[[11,3],[11,10],[19,19]],[[5,8],[9,11],[17,21]]],highway:[[[7,3],[3,21]],[[17,3],[21,21]],[[12,3],[12,7]],[[12,10],[12,14]],[[12,17],[12,21]]],street:iconPaths.path})
Object.assign(iconPaths,{
  bridge:[[[2,16],[6,6],[18,6],[22,16],[2,16]],[[5,10],[19,10]],[[10,6],[10,10]],[[14,6],[14,10]]],
  reactor:[[[12,2],[21,7],[21,17],[12,22],[3,17],[3,7],[12,2]],[[14,6],[9,13],[14,13],[10,18]]],
  hab:[[[3,9],[7,5],[17,5],[21,9],[21,15],[17,19],[7,19],[3,15],[3,9]],[[6,11],[18,11]],[[6,14],[18,14]]],
  relay:[[[4,6],[6,14],[12,17],[19,16],[4,6]],[[11,11],[16,5]],[[14,4],[17,6]],[[10,17],[8,21],[16,21]]]
})
Object.assign(iconPaths,{
  plaza:[[[3,16],[21,16],[18,20],[6,20],[3,16]],[[12,16],[12,3]],[[5,10],[6,7],[9,7],[12,12],[15,7],[18,7],[19,10]]],
  shop:iconPaths.district,pole:iconPaths.lantern,
  auto:[[[3,11],[6,6],[18,6],[21,11],[21,17],[3,17],[3,11],[21,11]],[[5,17],[5,20]],[[19,17],[19,20]],[[6,14],[8,14]],[[16,14],[18,14]]]
})
const ruleIcons={
  court:'house',terrace:'plaza',greenbelt:'flower',yard:'wall',railside:'rail',underpass:'bridge',park:'flower',alley:'wall',garden:'flower',plaza:'plaza',walk:'path',
  merge:'junction',pier:'tower',portal:'rail',arcadePass:'door',transfer:'bridge',lift:'highway',stackRoad:'rail',track:'rail',fire:'fence',bannerAd:'window',drumAd:'reactor',crownCity:'relay',spanCity:'bridge',verge:'auto',serviceWire:'path',viaduct:'highway',pedestrian:'hab',
  corbel:'tower',seam:'house',abutment:'wall',waterArch:'river',fenceJoint:'fence',rubble:'wall',castleWall:'wall',
  dormer:'window',balcony:'fence',lookout:'tower',crown:'tower',bays:'window',gable:'house',lancet:'window',
  frame:'house',shutters:'window',banner:'decor',bunting:'path',market:'door',rooftop:'tower',
  doorway:'door',arch:'wall',gate:'fence',crossing:'river',terrainSteps:'terrain',entranceSteps:'terrain',
  drain:'wall',archWidth:'wall',merged:'window',laundry:'path',lowWindow:'door',cornerWindow:'window',
  nest:'house',chimney:'chimney',supports:'house',wallLantern:'lantern',ivy:'decor',lilies:'flower',
  doorClutter:'door',windowClutter:'window',gateClutter:'fence'
}

function icon(name,size=42) {
  const el=document.createElement('canvas')
  el.width=el.height=size
  el.dataset.icon=name
  el.setAttribute('aria-hidden','true')
  return el
}

function paintIcon(el) {
  const ctx=el.getContext('2d'), scale=el.width/24
  const lines=iconPaths[el.dataset.icon]??iconPaths.arrow
  ctx.setTransform(scale,0,0,scale,0,0)
  ctx.clearRect(0,0,24,24)
  ctx.strokeStyle=getComputedStyle(el).color
  ctx.lineWidth=1.55
  ctx.lineCap=ctx.lineJoin='round'
  for (const line of lines) {
    const [a,...rest]=line
    ctx.beginPath()
    ctx.moveTo(...a)
    for (const b of rest) ctx.lineTo(...b)
    ctx.stroke()
  }
}

Object.assign(iconPaths,{park:iconPaths.flower,flats:iconPaths.district,club:iconPaths.house,office:iconPaths.tower,drum:iconPaths.reactor,arcade:iconPaths.bridge,stack:iconPaths.bridge,works:iconPaths.chimney})
const options=new URLSearchParams(location.search)
if (options.get('kit')==='utility') $('#kit').value='utility'
for (const [key,item] of Object.entries(studies)) $('#scene').append(new Option(item.name,key))
let preset=Object.hasOwn(studies,options.get('scene'))?options.get('scene'):'sample'
const metro=()=>preset==='metro'
const limits=o=>metro()?[0,36]:profileLimits(o)
const metroWidths=Object.fromEntries(Object.entries(presetsMetro).map(([key,v])=>[key,v[0]]))
let metroView='avenue',metroTurn=0,bounds=villageBounds
const metroEditing=()=>metroView==='edit'||metroView==='plan'
const canvasAspect=()=>canvas.clientWidth/Math.max(1,canvas.clientHeight)
const fitPlot=(bounds,padding=1.08)=>padding*Math.max(bounds[1],bounds[0]/Math.max(.1,canvasAspect()))
function metroCamera(name) {
  metroView=name
  plan=name==='plan'
  activeRule=null
  camera.perspective=!plan
  if (metroEditing()) {
    Object.assign(camera,{yaw:plan?0:.38,pitch:plan?Math.PI/2:1.13,target:[0,plan?0:12,0],scale:fitPlot(metroBounds,plan?1.08:1.4)})
  } else if(!scene.some(o=>o.id===1&&o.type==='street'&&JSON.stringify(o.points)===JSON.stringify(studies.metro.make()[0].points))){
    Object.assign(camera,streetView(resolveMetro(scene),name))
  } else {
    const [eye,yaw,pitch]={
      avenue:[[5.85,1.84,20.7],.32,-.302],
      train:[[8,14,3],1.08,.04],
      skyline:[[9,39,81],.16,.186]
    }[name]
    Object.assign(camera,{yaw,pitch,scale:6.25,target:add(eye,mul(axes({yaw,pitch}).forward,10))})
  }
  needsBuild=true
  nav.refresh()
}
const names={...toolNames,...metroTools}
const modeTools=()=>metro()?metroTools:toolNames
let plan=false,section=0,editorMode
const rotatePart=(a,step)=>((a+step+540)%360)-180
let scene=studies[preset].make(),rich=true,selection=0,tool='select',nextId=1000
if (options.get('view')==='clean') document.body.classList.add('clean')
let renderer, model, committedMetro, needsBuild=true, panel='rules', activeRule=null, activeOccurrence=0
let gesture=null, cursor=null, draft=null, preview=null, hover=null, controlsStart=null
let pointIndex=-1, inserting=false, placementRotation=0, towerShape='round', placementRoof=true, justPlaced=null, duplicate=false
const snapToggle=$('#snap-enabled')
let snap=null,shiftHeld=false
const strokeCache=new WeakMap()
const history=[], future=[]
const width={street:1.25,rail:.8,highway:1.55,path:1.25,wall:.44,fence:.25,river:3.05}
const wallLabel=b=>{
  if (!b.heights) return contactRules[wallStyle(b)]?.[0]??'Masonry wall'
  const wall=resolveStroke(b)
  const styles=wall.stations.map(s=>wallStyle(wall,s))
  return [...new Set(styles)].map(key=>contactRules[key]?.[0]??'Masonry wall').join(' · ')
}
const wallOptions=()=>({width:width.wall,h:Number($('#tool-height').value)})
const presets={street:[.85,2],rail:[.65,1.25],highway:[1.2,2.5],path:[.55,2.8],wall:[.22,1.6],fence:[.16,.48],river:[.8,5.1]}

function configureEditor() {
  const mode=metro()?'metro':'village'
  if (mode===editorMode) return
  editorMode=mode
  bounds=metro()?metroBounds:villageBounds
  camera.orthographicDepth=metro()?1024:320
  $('#metro-controls').hidden=!metro()
  $('#clear').textContent=metro()?'Empty city':'Empty village'
  document.body.classList.toggle('city',mode!=='village')
  $('.detail-set').hidden=mode!=='village'
  $('#workspace').setAttribute('aria-label','Editable '+mode)
  canvas.setAttribute('aria-label','3D '+mode+' canvas')
  for (const el of document.querySelectorAll('[data-icon]')) paintIcon(el)
  $('#tools').replaceChildren()
  $('#rule-list').replaceChildren()
  for (const key of Object.keys(modeTools())) {
    if (['house','door','erase'].includes(key)) {
      const spacer=document.createElement('div')
      spacer.className='tool-break'
      toolRoot.append(spacer)
    }
    const b=document.createElement('button')
    b.className='tool'
    b.dataset.tool=key
    b.title=metro()?metroTools[key]:toolInstructions[key]
    b.setAttribute('aria-label',metro()?metroTools[key]:names[key])
    b.append(icon(key),document.createTextNode(metro()?metroTools[key]:names[key]))
    b.addEventListener('click',()=>setTool(key))
    toolRoot.append(b)
  }

  for (const [rule,[name,description]] of Object.entries(metro()?metroRules:rules)) {
    const b=document.createElement('button')
    b.className='rule'
    b.dataset.rule=rule
    b.setAttribute('aria-pressed','false')
    const badge=document.createElement('span')
    badge.className='rule-icon'
    badge.append(icon(metro()&&rule==='crossing'?'highway':ruleIcons[rule]??'district'))
    const label=document.createElement('span')
    const strong=document.createElement('strong')
    const small=document.createElement('small')
    strong.textContent=name
    small.textContent=description
    label.append(strong,small)
    const count=document.createElement('span')
    count.className='count'
    count.textContent='0'
    b.append(badge,label,count)
    b.addEventListener('click',()=>locate(rule))
    $('#rule-list').append(b)
    paintIcon(badge.firstElementChild)
  }
}

function setTool(key) {
  configureEditor()
  if (!Object.hasOwn(modeTools(),key)) return
  if(metro()&&key!=='select'&&(!metroEditing()||camera.pitch<.32)){
    if(metroView==='focus'&&camera.pitch>1.4)metroView='edit'
    else metroCamera('edit')
  }
  tool=key
  needsBuild=true
  justPlaced=null
  inserting=false
  canvas.dataset.tool=key
  setInstruction()
  $('#snap-control').hidden=metro()||!['house','tower','select'].includes(key)
  $('#tool-options').hidden=!strokeTools.includes(key)
  $('#wall-options').hidden=key!=='wall'
  $('#angle-options').hidden=key!=='house'&&key!=='tower'
  $('#placement-shape-wrap').hidden=key!=='tower'
  if (strokeTools.includes(key)) {
    const input=$('#tool-width')
    input.min=(metro()?routeWidths:presets)[key][0]
    input.max=(metro()?routeWidths:presets)[key][1]
    input.step=key==='wall'?.01:.05
    input.value=(metro()?metroWidths:width)[key]
    $('#wall-finish').textContent=wallLabel(wallOptions())
    $('#tool-options label').textContent=`${metro()?metroTools[key]:names[key]} width`
    $('#tool-options output').textContent=`${(metro()?metroWidths:width)[key].toFixed(2)} m`
  }
  for (const b of toolRoot.querySelectorAll('button')) {
    b.setAttribute('aria-pressed',String(b.dataset.tool===key))
    paintIcon(b.firstElementChild)
  }
  updatePointer()
}

function snapshot() {
  return {scene:structuredClone(scene),rich,preset,selection,pointIndex}
}

function pushHistory(before) {
  committedMetro=null
  history.push(before)
  if (history.length>70) history.shift()
  future.length=0
  updateHistory()
}

function restore(state) {
  committedMetro=null
  scene=state.scene
  rich=state.rich
  if (preset!==state.preset) {
    preset=state.preset
    setPanel('rules')
    setTool('select')
    resetCamera()
  }
  selection=state.selection
  pointIndex=state.pointIndex
  inserting=false
  justPlaced=null
  activeRule=null
  draft=null
  preview=null
  needsBuild=true
  inspect()
  setInstruction()
  updatePointer()
  updateHistory()
}

function travelHistory(source,destination) {
  if (gesture||!source.length) return
  destination.push(snapshot())
  restore(source.pop())
}

function updateHistory() {
  $('#undo').disabled=!history.length
  $('#redo').disabled=!future.length
}

function change(action) {
  committedMetro=null
  const before=snapshot()
  action()
  pushHistory(before)
  needsBuild=true
  inspect()
}

function setPanel(name) {
  panel=name
  for (const key of ['rules','object','debug']) {
    $(`#${key}-tab`).setAttribute('aria-selected',String(key===name))
    $(`#${key}-panel`).hidden=key!==name
  }
  if(name!=='debug'){
    section=0
    $('#slice').value=0
    $('#slice-value').textContent='Off'
  }
  if (name==='object') inspect()
}

function select(id,show=true) {
  if (id!==selection) {
    pointIndex=-1
    inserting=false
  }
  selection=id
  setInstruction()
  activeRule=null
  needsBuild=true
  if (show&&panel!=='debug') setPanel(id?'object':'rules')
  else inspect()
}

const fields={
  house:[['w','Width',2.8,24,.1],['d','Depth',2.6,20,.1],['h','Wall height',1.8,20,.05],['y','Elevation',-1.3,8,.05],['pitch','Roof rise',.37,8,.05],['rotation','Rotation',-180,180,1,0]],
  tower:[['w','Width',1.8,16,.05],['h','Wall height',.35,24,.05],['y','Elevation',-1.3,8,.05],['pitch','Roof rise',.65,10,.05],['rotation','Rotation',-180,180,1,0]],
  terrain:[['r','Radius',1,5.1,.05],['h','Height',.3,2.2,.05]],
  window:[['y','Window height',-1,7,.05],['width','Window width',.48,2,.02,.78]],
  door:[['y','Floor reference',0,8,.05,0],['width','Door width',.65,2.4,.05,.94]]
}

function citySlider(root,key,name,value,min,max,step,unit,write) {
  const container=document.createElement('div')
  container.className='field'
  const label=document.createElement('label'),slider=document.createElement('input'),out=document.createElement('output')
  slider.type='range'
  slider.id='object-'+key
  Object.assign(slider,{min,max,step,value})
  label.htmlFor=slider.id
  label.append(name,out)
  out.textContent=value+unit
  slider.oninput=()=>{
    controlsStart??=snapshot()
    write(Number(slider.value))
    out.textContent=slider.value+unit
    needsBuild=true
  }
  slider.onchange=()=>{
    if (controlsStart) pushHistory(controlsStart)
    controlsStart=null
    if(metro())needsBuild=true
    inspect()
  }
  container.append(label,slider)
  root.append(container)
}

function inspect() {
  if (panel!=='object') return
  const place=$('#object-fields')
  const o=scene.find(x=>x.id===selection)
  place.replaceChildren()
  if (!o) {
    const p=document.createElement('p')
    p.textContent=metro()?'Draw a route or place a structure, park or plaza. Select an object to edit it.':'Select an object in the village to edit its dimensions or remove it.'
    place.append(p)
    return
  }
  const heading=document.createElement('h3')
  heading.textContent=metro()?metroTools[o.type]:o.roofUV?'Dormer':names[o.type]
  const tip=document.createElement('p')
  tip.textContent=o.points?'Drag a handle to reshape the spline, or double-click the curve to add a point.':
    o.host?'Drag with Select to move along the building.':'Drag with Select to move this object.'
  place.append(heading,tip)
  if(metro()&&!o.points){
    tip.textContent=isPublic(o)?'Drag to another site. Turn off Fill block to set a fixed footprint.':'Drag to move. Q / E rotates. Hold Shift to bypass curb alignment.'
    if(isPublic(o))toggleField(place,o,'fill','Fill block',o.fill!==false)
    for(const [key,label,lo,hi,step,unit] of [
      ['floors','Floors',1,60,1,''],['w',o.type==='drum'?'Diameter':'Width',9,isPublic(o)?60:120,.5,' m'],
      ['d','Depth',9,isPublic(o)?42:100,.5,' m'],['y','Underside',0,35,.5,' m'],['rotation','Rotation',-180,180,1,'°'],
      ['density','Tree density',0,100,1,'%'],['detail','Fittings',0,100,1,'%'],['seed','Variation',1,99,1,'']
    ]){
      if(isPublic(o)&&o.fill!==false&&['w','d','rotation'].includes(key))continue
      if(isPublic(o)?['floors','detail','y'].includes(key):key==='density')continue
      if(o.type==='drum'&&['d','detail'].includes(key))continue
      citySlider(place,key,label,o[key],lo,hi,step,unit,v=>{
        o[key]=v
        if(key==='w'&&o.type==='drum')o.d=v
      })
    }
  }
  let list=o.roofUV?[['width','Dormer width',.5,1.55,.05,.84]]:fields[o.type]??[]
  if (isBuilding(o)) {
    tip.textContent=o.type==='tower'?'Raise a tower partway into another façade for a corbelled base. Open galleries keep their posts.':
      'Above 4.25 m, place a door on an upper floor to grow a balcony. Place windows on the roof for dormers.'
    addBuildingFields(place,o)
    if (!hasRoof(o)) list=list.filter(([key])=>key!=='pitch')
  }
  if (strokeTools.includes(o.type)&&o.type!=='wall') list=[['width','Width',...(metro()?routeWidths:presets)[o.type],.05]]
  let finish
  if (o.type==='fence') list.push(['h','Fence height',...limits(o),.01,defaultHeight(o)])
  if (isRoute(o)) {
    citySlider(place,'grade','Maximum grade',gradeLimit(o),1,60,1,'%',v=>{o.grade=v})
    list.push(['h','Default elevation',...limits(o),.05,defaultHeight(o)])
    tip.textContent=o.type==='junction'?'Drag either end onto a road. Attached ends follow its height.': 'Set a point to 0 m for ground level. Crossings can lift the deck locally.'
    const y=document.createElement('p')
    y.id='deck-height'
    const current=model?.derived.routes?.find(r=>r.id===o.id)
    if (current) y.textContent='Deck elevation '+current.y.toFixed(2)+' m'
    place.append(y)
  }
  if (o.type==='wall') {
    finish=document.createElement('strong')
    finish.className='wall-label'
    finish.textContent=wallLabel(o)
    place.insertBefore(finish,tip)
    tip.textContent='Point heights taper the wall from rubble below 1.18 m to battlements at 2.85 m.'
    list=[['width','Width',...presets.wall,.01],['h','Wall height',.35,5.5,.01,2.48]]
  }
  if (adjustable(o)) {
    tip.textContent='Shift-drag a handle to change height. '+(o.type==='fence'?'Posts and rails follow the slope.':tip.textContent)
    addPointEditor(place,o)
  }
  for (const [key,name,min,max,step,initial] of list) {
    const wrapper=document.createElement('div')
    wrapper.className='field'
    const label=document.createElement('label')
    const range=document.createElement('input')
    range.id=`object-${key}`
    range.type='range'
    range.min=min
    range.max=max
    range.step=step
    range.value=o[key]??initial
    label.htmlFor=range.id
    const output=document.createElement('output')
    const format=value=>key==='rotation'?`${Math.round(value)}°`:`${Number(value).toFixed(2)} m`
    output.textContent=format(range.value)
    const caption=key==='w'&&isRound(o)?'Diameter':key==='h'&&o.heights?'Default height':name
    label.append(document.createTextNode(caption),output)
    range.addEventListener('input',()=>{
      if (!controlsStart) controlsStart=snapshot()
      o[key]=Number(range.value)
      if (key==='w'&&o.type==='tower') o.d=o.w
      output.textContent=format(o[key])
      if (finish) finish.textContent=wallLabel(o)
      needsBuild=true
    })
    range.addEventListener('change',()=>{
      if (controlsStart) pushHistory(controlsStart)
      controlsStart=null
      if(metro())needsBuild=true
      if (key==='h'&&adjustable(o)) inspect()
    })
    wrapper.append(label,range)
    place.append(wrapper)
  }
  if (o.points&&!adjustable(o)) addPointEditor(place,o)
  const actions=document.createElement('div')
  actions.className='object-actions'
  if (isBuilding(o)) {
    for (const [label,angle] of [['Rotate left',-15],['Rotate right',15]]) {
      const rotate=document.createElement('button')
      rotate.className='button quiet'
      rotate.textContent=label
      rotate.onclick=()=>rotateHouse(angle,o)
      actions.append(rotate)
    }
    const color=document.createElement('button')
    color.className='button quiet'
    color.textContent='Change finish'
    color.onclick=()=>change(()=>{o.palette=(o.palette+1)%5})
    actions.append(color)
  }
  const remove=document.createElement('button')
  remove.className='button quiet'
  remove.textContent='Remove'
  remove.onclick=()=>removeObject(o.id)
  actions.append(remove)
  place.append(actions)
}

function removeObject(id) {
  change(()=>{
    const removed=new Set([id])
    scene=scene.filter(o=>!removed.has(o.id)&&o.host!==id&&!removed.has(o.parent))
    if (selection===id || !scene.some(o=>o.id===selection)) select(0)
  })
}

function currentStroke(o) {
  const cached=strokeCache.get(o.points)
  if (!cached||!!cached.closed!==!!o.closed||cached.width!==o.width||cached.h!==o.h||cached.heights!==o.heights) strokeCache.set(o.points,resolveStroke(o))
  return strokeCache.get(o.points)
}

function selectedStroke() {
  return tool==='select'?scene.find(o=>o.id===selection&&o.points):null
}

function setInstruction() {
  if(metro()){
    $('#instruction').textContent=tool==='select'?selectedStroke()?'Drag points to reshape. Shift-drag for height. Double-click to split.':'Drag to move. Use Plan for hidden routes. G to explore.':tool==='erase'?'Click a structure or route to remove it.':tool==='junction'?'Draw from or to a road or highway. Shift for a straight ramp.':strokeTools.includes(tool)?'Drag to draw. Shift draws straight. Join ends to extend or close.':isPublic({type:tool})?'Click open ground to fill the block. Buildings and roads stay clear.':'Click to build. Q / E rotates. Shift bypasses alignment.'
    return
  }
  const active=selectedStroke()
  $('#instruction').textContent=inserting?'Click the selected curve to insert a point.':
    active&&adjustable(active)?'Drag a handle to move it. Shift-drag to change height. Double-click to insert.':
    active?'Drag a point to reshape the spline. Double-click the curve to insert a point.':toolInstructions[tool]+(strokeTools.includes(tool)?' Hold Shift for a straight line.':'')
}

function toggleField(place,o,key,name,value) {
  const wrapper=document.createElement('div')
  wrapper.className='field'
  const label=document.createElement('label')
  const input=document.createElement('input')
  input.type='checkbox'
  input.id='object-'+key
  input.checked=value
  label.htmlFor=input.id
  label.append(name,input)
  input.onchange=()=>change(()=>{o[key]=input.checked})
  wrapper.append(label)
  place.append(wrapper)
}

function addBuildingFields(place,o) {
  const toggle=(...args)=>toggleField(place,o,...args)
  toggle('roof','Roof',hasRoof(o))
  toggle('bays','Fill window bays',!!o.bays)
  toggle('storefront','Shop frontage',!!o.storefront)
  if (o.type!=='tower') {
    toggle('masonry','Stone façade',!!o.masonry)
    return
  }
  if (!isRound(o)) toggle('timber','Timber façade',!!o.timber)
  if (hasRoof(o)) {
    toggle('gallery','Open gallery',!!o.gallery)
    toggle('flare','Flared roof',!!o.flare)
  }
  const row=document.createElement('div')
  row.className='field'
  const shape=document.createElement('select')
  shape.id='object-shape'
  shape.append(new Option('Round','round'),new Option('Square','square'))
  shape.value=o.shape
  const shapeLabel=document.createElement('label')
  shapeLabel.htmlFor=shape.id
  shapeLabel.textContent='Shape'
  shape.onchange=()=>change(()=>changeTowerShape(o,shape.value,scene))
  row.append(shapeLabel,shape)
  place.append(row)
}

function addPointEditor(place,o) {
  const section=document.createElement('section')
  section.className='point-editor'
  if(o.points.length>=3)toggleField(place,o,'closed','Closed loop',!!o.closed)
  const label=document.createElement('label')
  label.htmlFor='spline-point'
  label.textContent='Spline point'
  const choose=document.createElement('select')
  choose.id='spline-point'
  choose.append(new Option('Select a point','-1'))
  o.points.forEach((_,i)=>choose.append(new Option(`Point ${i+1}`,String(i))))
  choose.value=String(pointIndex)
  choose.onchange=()=>{pointIndex=Number(choose.value);inspect();needsBuild=true}
  const actions=document.createElement('div')
  actions.className='object-actions'
  const insert=document.createElement('button')
  insert.className='button quiet'
  insert.textContent='Insert point'
  insert.setAttribute('aria-pressed',String(inserting))
  insert.onclick=()=>{
    const enable=!inserting
    setTool('select')
    inserting=enable
    setInstruction()
    inspect()
  }
  const remove=document.createElement('button')
  remove.className='button quiet'
  remove.textContent='Remove point'
  remove.disabled=pointIndex<0||o.points.length<3
  remove.onclick=()=>removePoint(o)
  actions.append(insert,remove)
  section.append(label,choose)
  if (adjustable(o)) {
    const row=document.createElement('div')
    row.className='object-actions'
    const linked=attachedEnd(o,pointIndex)
    if(linked){
      const message=document.createElement('p')
      message.textContent='Height follows '+metroTools[linked.host.type]+' '+linked.host.id
      section.append(message)
    }else if (pointIndex>=0) {
      const i=pointIndex
      citySlider(section,'point-height','Point height',pointValue(o,i),...limits(o),.01,' m',v=>{
        setHeight(o,i,v)
        if (o.type==='wall') $('.wall-label').textContent=wallLabel(o)
      })
      if (o.heights?.[i]!=null) {
        const reset=document.createElement('button')
        reset.className='button quiet'
        reset.textContent='Use default'
        reset.onclick=()=>change(()=>setHeight(o,i,null))
        row.append(reset)
      }
    }
    if (o.heights) {
      const level=document.createElement('button')
      level.className='button quiet'
      level.textContent='Flatten all'
      level.onclick=()=>change(()=>{delete o.heights})
      row.append(level)
    }
    if (row.children.length) section.append(row)
  }
  section.append(actions)
  place.append(section)
}

function removePoint(o) {
  if (pointIndex<0||o.points.length<3) return
  change(()=>{
    if(o.joins&&(pointIndex===0||pointIndex===o.points.length-1))o.joins[pointIndex?1:0]=null
    if(o.lines){
      const keep=o.points.map((_,i)=>i).filter(i=>i!==pointIndex)
      o.lines=keep.slice(0,o.closed&&keep.length>2?keep.length:-1).map(i=>!!o.lines[i]&&((i+1)%o.points.length!==pointIndex||!!o.lines[pointIndex]))
    }
    o.points=o.points.filter((_,i)=>i!==pointIndex)
    if(o.points.length<3)delete o.closed
    if (o.heights) {
      o.heights=o.heights.filter((_,i)=>i!==pointIndex)
      if (o.heights.every(v=>v==null)) delete o.heights
    }
    pointIndex=Math.min(pointIndex,o.points.length-1)
  })
}

function rotateHouse(delta,building) {
  const wrap=angle=>((angle+180)%360+360)%360-180
  if (building) {
    change(()=>{building.rotation=wrap((building.rotation??0)+delta)})
  } else if (tool==='house'||tool==='tower') {
    placementRotation=wrap(placementRotation+delta)
    $('#placement-angle').value=placementRotation
    $('#angle-options output').textContent=`${placementRotation}°`
    updatePointer()
  }
}

function locate(rule) {
  if (!model) return
  const events=model.events.filter(e=>e.rule===rule)
  if (!events.length) return
  if(metro())focusMetro(model.derived,events)
  activeOccurrence=activeRule===rule?(activeOccurrence+1)%events.length:0
  activeRule=rule
  const e=events[activeOccurrence], pos=project(canvas,camera,point3(e.p,e.y))
  if(metro()){
    plan=false
    metroView='focus'
    camera.perspective=true
    Object.assign(camera,e.view)
    nav.refresh()
    needsBuild=true
  } else if (Object.hasOwn(architectureRules,rule)||Object.hasOwn(contactRules,rule)||rule==='arch'||rule==='archWidth') {
    camera.target=point3(e.p,e.y)
    camera.scale=5.2
    camera.pitch=.34
    camera.yaw=.42
    const host=model.derived.houses.find(h=>h.id===e.owner)
    const center=host??model.derived.dormers.find(o=>o.id===e.owner)?.h
    if (center&&Math.hypot(e.p[0]-center.x,e.p[1]-center.z)>.25) camera.yaw=Math.atan2(e.p[0]-center.x,e.p[1]-center.z)+.29
    if (e.facing) {
      camera.yaw=Math.atan2(e.facing[0],e.facing[1])+.21
      camera.scale=3.35
      camera.pitch=rule==='corbel'?.105:.28
    }
  } else if (pos[0]<100 || pos[0]>canvas.clientWidth-72 || pos[1]<78 || pos[1]>canvas.clientHeight-64) {
    camera.target=point3(e.p,e.y)
  }
  updateRules()
}

function ruleLabel(name) {
  if (metro()) return metroRules[name][0]
  return $('#kit').value==='utility'&&utilityLabels[name]||rules[name][0]
}

$('#kit').onchange=()=>{needsBuild=true}

function updateRules() {
  if (!model) return
  const counts={}
  for (const e of model.events) counts[e.rule]=(counts[e.rule]??0)+1
  $('#rule-stat').textContent=Object.keys(counts).length
  $('#cut-stat').textContent=model.cuts
  $('#object-stat').textContent=scene.length===1?'1 object':scene.length+' objects'
  if (metro()) {
    const d=model.derived
      for(const b of document.querySelectorAll('[data-metro]'))b.setAttribute('aria-pressed',String(b.dataset.metro===metroView))
    const picker=$('#metro-pick')
    const choices=scene.map(o=>metroTools[o.type]+' · '+o.id)
    if (picker.dataset.list!==choices.join('|')) {
      picker.dataset.list=choices.join('|')
      picker.replaceChildren(new Option('Inspect an object…','0'),...choices.map((label,i)=>new Option(label,scene[i].id)))
    }
    picker.value=String(selection)
    const deck=d.routes.find(r=>r.id===selection)
    if (deck&&$('#deck-height')) {
      const s=deck.knots[pointIndex]
      const y=s==null?deck.y:deckAt(deck,s)
      const label=s==null&&(deck.heights||deck.lifts.length)?'Peak elevation':s!=null?deck.type==='rail'?'Track':y>.17?'Freeway':'Street':'Deck elevation'
      $('#deck-height').textContent=deck.problem??label+' '+y.toFixed(2)+' m'+(s!=null&&y>heightAt(deck,s)+.12?' · grade or clearance':'')
    }
  }
  for (const b of $('#rule-list').children) {
    const rule=b.dataset.rule
    const count=counts[rule]??0
    b.querySelector('strong').textContent=ruleLabel(rule)
    b.disabled=count===0
    b.lastElementChild.textContent=count
    b.setAttribute('aria-pressed',String(rule===activeRule))
  }
}

function updatePin() {
  const pin=$('#focus-pin')
  const events=activeRule&&model?model.events.filter(e=>e.rule===activeRule):[]
  if (!events.length) {
    pin.hidden=true
    return
  }
  if(metro()&&!events[0].view)focusMetro(model.derived,events)
  if(metro())events.sort((a,b)=>b.view.score-a.view.score)
  const e=events[activeOccurrence%events.length]
  const [x,y]=project(canvas,camera,point3(e.p,e.y))
  pin.hidden=x<19||y<25||x>canvas.clientWidth-19||y>canvas.clientHeight-18
  pin.style.left=`${x}px`
  pin.style.top=`${y}px`
  pin.lastElementChild.textContent=e.detail??ruleLabel(e.rule)
}

function planePoint(ray,y) {
  return point2(add(ray.origin,mul(ray.dir,(y-ray.origin[1])/(ray.dir[1]||1e-6))))
}

function rayGround(ray) {
  const ground=y=>planePoint(ray,y)
  const p=ground(0)
  for (const h of scene.filter(o=>o.type==='terrain').sort((a,b)=>b.h-a.h)) {
    const q=ground(h.h)
    if (Math.hypot(q[0]-h.x,(q[1]-h.z)*1.16)<h.r*.9) return q
  }
  return p
}

function intersectFace(ray,a,b) {
  const o=point2(ray.origin), v=point2(ray.dir), w=sub(b,a), d=sub(a,o)
  const den=v[0]*w[1]-v[1]*w[0]
  if (Math.abs(den)<.000001) return null
  const t=(d[0]*w[1]-d[1]*w[0])/den, u=(d[0]*v[1]-d[1]*v[0])/den
  if (u<0||u>1||t<0) return null
  return {t,u,position:add(ray.origin,mul(ray.dir,t))}
}

function cityLayout(){
  return committedMetro??=resolveMetro(scene)
}

function pick(ray,{surface=false,roof=false,slopes=false}={}) {
  if (metro()) return pickMetro(ray,cityLayout(),plan)
  const land=rayGround(ray)
  const buildings=scene.filter(isBuilding)
  const buried=(owner,position,inset)=>{
    const p=point2(position),y=position[1]
    return buildings.some(h=>h!==owner&&solidAt(h,p,y,y,-inset))
  }
  let best=null
  const record=hit=>{
    if (!best||hit.t<best.t) best=hit
  }
  for (const o of buildings) {
    for (const f of faces(o)) {
      for (let i=1;i<f.points.length;i++) {
        const hit=intersectFace(ray,f.points[i-1],f.points[i])
        if (!hit) continue
        const y=hit.position[1]
        if (y<Math.max(o.y,-.15)||y>o.y+o.h||buried(o,hit.position,.012)) continue
        const st=f.stations[i-1],u=(st+hit.u*(f.stations[i]-st))/f.len
        const aperture=!surface&&!roof&&model?.derived.openings.find(a=>a.h.id===o.id&&a.side===f.side&&
          faceDistance(f,a.u,u*f.len)<a.w*.56&&Math.abs(y-(a.kind==='door'?a.y+a.height*.5:a.y))<a.height*.55)
        const feature=aperture?scene.find(a=>a.host===o.id&&aperture.sources.includes(a.id)):null
        record({...hit,o:feature??o,u,side:f.side})
      }
    }
    for (const [a,b,c,d] of roofFacets(o)) {
      const t=triangleHit(ray,a,b,c)??(d?triangleHit(ray,a,c,d):null)
      if (t===null) continue
      const position=add(ray.origin,mul(ray.dir,t))
      if (!buried(o,position,0)) record({o,t,position,roof:true})
    }
    if (!hasRoof(o)&&!roof&&!surface) {
      const y=o.y+o.h-.38
      const p=planePoint(ray,y),t=(y-ray.origin[1])/ray.dir[1]
      if (inside(o,p,-.19)) record({o,t,position:point3(p,y)})
    }
  }
  if (!roof) for (const o of scene.filter(o=>o.type==='wall'||o.type==='fence')) {
    const curve=currentStroke(o),{points,stations}=curve
    if (o.type==='wall'&&!surface) {
      const edge=(i,k)=>point3(add(points[i],joinOffset(points,i,k*(widthAt(curve,stations[i])*.5+.07))),
        terrainAt(scene,points[i])+wallHeight(curve,stations[i])+.14)
      let a=edge(0,-1),b=edge(0,1)
      for (let i=1;i<points.length;i++) {
        const c=edge(i,-1),d=edge(i,1)
        const t=triangleHit(ray,a,b,d)??triangleHit(ray,a,d,c)
        if (t!==null) {
          const position=add(ray.origin,mul(ray.dir,t)),p=point2(position)
          const s=stations[i-1]+closest(p,points[i-1],points[i]).t*(stations[i]-stations[i-1])
          if (barrierContains(curve,model?.derived.gaps??[],s,position[1],terrainAt(scene,p))) record({o,t,position})
        }
        a=c
        b=d
      }
    }
    for (let i=1;i<points.length;i++) {
      const hit=intersectFace(ray,points[i-1],points[i])
      if (!hit) continue
      const y=terrainAt(scene,point2(hit.position))
      const s=stations[i-1]+hit.u*(stations[i]-stations[i-1])
      if (barrierContains(curve,model?.derived.gaps??[],s,hit.position[1],y)) record({o,...hit,side:i-1})
    }
  }
  if (roof) return best?.roof?best:null
  if (surface) return best?.roof&&!slopes?null:best
  function pickDetail(id,p,y,r) {
    const o=scene.find(o=>o.id===id)
    if (!o) return
    const position=point3(p,y)
    const delta=sub(position,ray.origin), t=dot(ray.dir,delta)
    const d=distance(position,add(ray.origin,mul(ray.dir,t)))
    if (d<r && t>0) record({o,position,t:t-Math.sqrt(r*r-d*d)})
  }
  for (const o of model?.derived.dormers??[]) {
    pickDetail(o.id,o.p,o.y+o.height*.5,Math.max(o.width*.56,o.height*.5))
  }
  for (const ch of model?.derived.chimneys??[]) {
    pickDetail(ch.id,ch.p,roofHeight(ch.h,ch.p)+ch.height*.63,Math.max(.20,ch.w*.68))
  }
  for (const item of model?.derived.decorations??[]) {
    const offset=item.type==='ivy'?.86:item.type==='flowers'?.2:0
    const radius=item.type==='lantern'?.23:item.type==='ivy'?.41:.53
    pickDetail(item.id,item.p,item.y+offset,radius)
  }
  for (const o of scene) {
    if (!['path','river','terrain'].includes(o.type)) continue
    const threshold=(o.width??o.r)*.5+.2
    const on=o.points?nearest(land,currentStroke(o).points).d<threshold:distance(land,[o.x,o.z])<o.r*.88
    if (on) {
      const y=terrainAt(scene,land)
      record({o,position:point3(land,y),t:(y-ray.origin[1])/ray.dir[1]+(o.type==='river'?.06:0)})
    }
  }
  return best
}

function restrict(p,margin=[.28,.28]) {
  return p.map((v,i)=>clamp(v,-bounds[i]+margin[i],bounds[i]-margin[i]))
}

function simplify(points,tolerance) {
  if (points.length<=2) return points
  let split=0,max=tolerance
  for (let i=1;i<points.length-1;i++) {
    const q=closest(points[i],points[0],points.at(-1))
    if (q.d>max) {
      split=i
      max=q.d
    }
  }
  if (!split) return [points[0],points.at(-1)]
  return simplify(points.slice(0,split+1),tolerance).slice(0,-1).concat(simplify(points.slice(split),tolerance))
}

function withinPlot(p) {
  return p.every((v,i)=>Math.abs(v)<=bounds[i])
}

function anchoredChimney(hit,id) {
  const h=hit.o, [x,z]=houseLocal(h,point2(hit.position))
  return {id,type:'chimney',host:h.id,side:0,u:clamp(x/h.w+.5,.015,.985),y:clamp(z/(h.d*.5),-1,1)}
}

function anchoredOpening(hit,o) {
  const h=hit.o
  if (hit.roof) {
    const [x,z]=houseLocal(h,point2(hit.position))
    return {id:o.id,type:o.type,host:h.id,width:o.width,roofUV:[x*2/h.w,z*2/h.d]}
  }
  return {id:o.id,type:o.type,host:h.id,width:o.width,side:hit.side,u:hit.u,y:hit.position[1]-h.y}
}

function alignBuilding(o,ray) {
  if (!snapToggle.checked||shiftHeld) return null
  const target=o.type==='house'?'path':'wall'
  const curves=scene.filter(s=>s.type===target).map(currentStroke)
  if (!curves.length) return null
  const hit=ray&&target==='wall'?pick(ray):null
  const wallHit=hit?.o.type==='wall'?{id:hit.o.id,p:point2(hit.position)}:null
  return snapBuilding(o,curves,bounds,wallHit)
}

function proposal(ray,id) {
  if(metro()){
    const p=rayGround(ray)
    if(ray.dir[1]>=0||!withinPlot(p))return null
    if(strokeTools.includes(tool))return {position:point3(p,.12)}
    const o=building(id,tool,...p,metroTurn)
    const aligned=!shiftHeld&&attach(o,cityLayout().routes)
    const object=aligned||o
    return {object,position:[object.x,object.y+.16,object.z],alignment:aligned?{object,target:'street'}:null}
  }
  const land=rayGround(ray),p=restrict(land),y=terrainAt(scene,p)
  let object,position=point3(p,y+.06)
  if (['house','terrain','flower'].includes(tool) && !withinPlot(land)) return null
  switch (tool) {
    case 'house': {
      const [x,z]=restrict(p,[2.3,2.5])
      object={id,type:tool,x,z,w:4.25,d:3.65,y,h:2.86,
        pitch:1.32,palette:id%4,rotation:placementRotation,roof:placementRoof}
      break
    }
    case 'tower': {
      const [x,z]=restrict(p,[2.3,2.5])
      object={id,type:tool,shape:towerShape,x,z,w:3.05,d:3.05,
        y,h:4.37,pitch:2.47,palette:id%4,rotation:placementRotation,roof:placementRoof}
      break
    }
    case 'terrain': {
      const [x,z]=restrict(p,[3.1,2.85])
      object={id,type:tool,x,z,r:2.65,h:.9}
      break
    }
    case 'window':
    case 'door': {
      const hit=pick(ray,{surface:true,slopes:tool==='window'})
      if (!hit||!isBuilding(hit.o)) return null
      object=anchoredOpening(hit,{id,type:tool})
      position=hit.position
      break
    }
    case 'chimney': {
      const hit=pick(ray,{roof:true})
      if (!hit) return null
      object=anchoredChimney(hit,id)
      position=hit.position
      break
    }
    case 'lantern':
    case 'decor': {
      const hit=pick(ray,{surface:true})
      if (!hit&&!withinPlot(land)) return null
      const q=hit?point2(hit.position):p
      object={id,type:tool,x:q[0],z:q[1]}
      position=hit?.position??position
      break
    }
    case 'flower': {
      const [x,z]=flowerCenter(p)
      object={id,type:tool,x,z}
      position=[x,y+.09,z]
      break
    }
    default:
      return strokeTools.includes(tool)&&withinPlot(land)?{position}:null
  }
  if (isBuilding(object)) {
    const alignment=alignBuilding(object,ray)
    if (!withinPlot(land)&&!alignment) return null
    if (alignment) {
      object=alignment.object
      object.y=terrainAt(scene,[object.x,object.z])
    }
    return {object,position:[object.x,object.y+.06,object.z],alignment}
  }
  return {object,position}
}

function acceptsOpening(o,d) {
  if (o.type!=='window'&&o.type!=='door') return true
  if (o.roofUV) return d.dormers.some(a=>a.id===o.id)
  return d.openings.some(a=>a.sources.includes(o.id))
}

function existingFlower(o) {
  if (o.type!=='flower') return false
  const p=flowerCenter([o.x,o.z])
  return scene.some(a=>a.id!==o.id&&a.type==='flower'&&distance(flowerCenter([a.x,a.z]),p)<1e-6)
}

function setHover(candidate) {
  if (JSON.stringify(hover)===JSON.stringify(candidate)) return
  hover=candidate
  needsBuild=true
}

function attachedEnd(o,i){
  return o.type==='junction'&&!o.closed&&displayedCurve(o).ends?.find(e=>(e.k?o.points.length-1:0)===i)
}

function rampEnd(xy){
  const local=localPointer(xy)
  let best=null,score=Infinity
  for(const r of cityLayout().routes){
    if(r.rail||r.type==='junction')continue
    const screen=r.points.map((p,i)=>project(canvas,camera,point3(p,r.deck(r.stations[i]))))
    const {d,segment:i,t}=nearest(local,screen)
    const p=add(r.points[i],mul(sub(r.points[i+1],r.points[i]),t))
    const s=r.stations[i]+(r.stations[i+1]-r.stations[i])*t
    const position=point3(p,r.deck(s))
    const width=distance(project(canvas,camera,position),project(canvas,camera,add(position,[r.width/2,0,0])))
    if(d<width+13&&d<score){
      score=d
      best={p,position,socket:{id:r.id,u:s/r.length}}
    }
  }
  return best
}
function roadEnd(xy){
  if(tool==='junction')return rampEnd(xy)
  if(!metro()||!['street','highway'].includes(tool))return null
  let best=null,limit=18
  const local=localPointer(xy)
  for(const r of cityLayout().routes){
    if(r.type!==tool||r.closed)continue
    for(const index of [0,r.o.points.length-1]){
      const p=r.o.points[index],position=point3(p,r.deck(r.knots[index])+.09)
      const d=distance(local,project(canvas,camera,position))
      if(d<limit){
        limit=d
        best={o:r.o,index,p,position}
      }
    }
  }
  return best
}

function updatePointer() {
  const marker=$('#pointer')
  canvas.classList.toggle('knot-hover',!gesture&&cursor!==null&&knotAt(cursor)>=0)
  const show=cursor&&renderer&&!gesture&&tool!=='select'&&tool!=='erase'
  const blocked=show&&justPlaced&&distance(cursor,justPlaced)<3
  const candidate=show&&!blocked?roadEnd(cursor)??proposal(screenRay(canvas,camera,...cursor),nextId):null
  if (!gesture) {
    snap=candidate?.alignment??null
  }
  duplicate=Boolean(candidate?.object&&existingFlower(candidate.object))
  setHover(duplicate?null:candidate?.object??null)
  marker.hidden=!candidate?.position
  if (candidate?.position) {
    const [x,y]=project(canvas,camera,candidate.position)
    marker.style.left=`${x}px`
    marker.style.top=`${y}px`
  }
}

function displayedCurve(o) {
  return model?.derived.strokes?.find(r=>r.id===o.id)??(metro()?corridor(o):currentStroke(o))
}

function pointHeight(curve,p,s) {
  const base=terrainAt(scene,p)
  if (isRoute(curve)) return deckAt(curve,s)+.06
  if (curve.type==='wall') return base+wallCrest(curve,s)+.045
  return base+(curve.type==='fence'?heightAt(curve,s)+.08:.12)
}

function localPointer(p) {
  const r=canvas.getBoundingClientRect()
  return [p[0]-r.left,p[1]-r.top]
}

function controlPosition(curve,p,i){
  if(!curve?.ends)return p
  if(i===0)return curve.points[0]
  return i===curve.knots.length-1?curve.points.at(-1):p
}

function knotAt(xy) {
  const o=selectedStroke()
  if (!o) return -1
  const p=localPointer(xy)
  const curve=displayedCurve(o)
  let index=-1,limit=14
  for (const [i,q] of o.points.entries()) {
    const v=controlPosition(curve,q,i)
    const d=distance(p,project(canvas,camera,point3(v,pointHeight(curve,v,curve.knots[i]))))
    if (d<limit) {
      index=i
      limit=d
    }
  }
  return index
}

let lastTrace
function routeLines(){
  const el=$('#route-lines')
  el.hidden=!metro()||camera.eye||(!plan&&!selectedStroke())
  if(el.hidden){lastTrace=null;return}
  const w=canvas.clientWidth,h=canvas.clientHeight
  const stamp=[w,h,selection,plan,camera.yaw,camera.pitch,camera.scale,...camera.target,camera.perspective].join()
  if(lastTrace?.model===model&&lastTrace.stamp===stamp)return
  lastTrace={model,stamp}
  el.width=w
  el.height=h
  const ctx=el.getContext('2d')
  for(const r of model.derived.routes){
    const active=r.id===selection
    if(!plan&&!active)continue
    ctx.beginPath()
    for(let j=0;j<r.points.length;j++){
      if(j%3&&j!==r.points.length-1)continue
      const v=project(canvas,camera,point3(r.points[j],r.deck(r.stations[j])+.18))
      ctx.lineTo(...v)
    }
    ctx.lineWidth=active?3:1.7
    ctx.strokeStyle=active?'#bffff4':r.rail?'#ff738d':r.type==='highway'?'#ffbf4d':'#4ae7dc'
    ctx.setLineDash(active?[]:[7,4])
    ctx.stroke()
  }
}

function updateHandles() {
  routeLines()
  const root=$('#spline-handles')
  const drawing=gesture?.mode==='stroke'
  const o=selectedStroke(),points=drawing?(shiftHeld?[]:gesture.points.slice(0,1)):(preview?.id===o?.id?preview?.points:null)??o?.points??[]
  root.hidden=points.length===0
  if (!points.length) return
  while (root.children.length>points.length) root.lastElementChild.remove()
  while (root.children.length<points.length) {
    const el=document.createElement('span')
    el.className='spline-handle'
    root.append(el)
  }
  const curve=drawing?null:displayedCurve(o)
  points.forEach((p,i)=>{
    const v=controlPosition(curve,p,i)
    const [x,y]=project(canvas,camera,point3(v,drawing?gesture.start?.position[1]??0:pointHeight(curve,v,curve.knots[i])))
    const el=root.children[i]
    el.style.left=`${x}px`
    el.style.top=`${y}px`
    el.classList.toggle('active',drawing?!!draft?.closed:i===pointIndex)
    el.classList.toggle('end',!curve?.closed&&(i===0||i===points.length-1))
  })
}

function insertPoint(o,xy) {
  const curve=displayedCurve(o),q=localPointer(xy)
  const screen=curve.points.map((p,i)=>project(canvas,camera,point3(p,pointHeight(curve,p,curve.stations[i]))))
  const hit=nearest(q,screen)
  if (hit.d>17||knotAt(xy)>=0) return
  const index=curve.spans[hit.segment]+1
  const a=curve.points[hit.segment],b=curve.points[hit.segment+1]
  const p=add(a,mul(sub(b,a),hit.t))
  if (distance(p,o.points[index-1])<.12||distance(p,o.points[index%o.points.length])<.12) return
  change(()=>{
    o.points=[...o.points.slice(0,index),p,...o.points.slice(index)]
    if(o.lines)o.lines.splice(index-1,1,!!o.lines[index-1],!!o.lines[index-1])
    if (o.heights) {
      const s=curve.stations[hit.segment]+hit.t*(curve.stations[hit.segment+1]-curve.stations[hit.segment])
      o.heights.splice(index,0,Math.round(heightAt(curve,s)*100)/100)
    }
    pointIndex=index
    inserting=false
    setInstruction()
  })
}

canvas.addEventListener('contextmenu',e=>e.preventDefault())
canvas.addEventListener('dblclick',e=>{
  const o=selectedStroke()
  if (o) insertPoint(o,[e.clientX,e.clientY])
})
canvas.addEventListener('pointerdown',e=>{
  if (!renderer||gesture||e.button>2) return
  shiftHeld=e.shiftKey
  const xy=[e.clientX,e.clientY]
  cursor=xy
  const ray=screenRay(canvas,camera,...xy)
  const p=restrict(rayGround(ray))
  if (e.button!==0||e.altKey) {
    gesture={mode:e.button===1||e.shiftKey?'pan':'orbit',xy,camera:structuredClone(camera)}
  } else if (strokeTools.includes(tool)) {
    if (!withinPlot(rayGround(ray))) return
    const start=roadEnd(xy)
    gesture={mode:'stroke',xy,start,points:[start?.p??p]}
  } else if (tool==='select') {
    const o=selectedStroke()
    if (o&&inserting) {
      insertPoint(o,xy)
      return
    }
    const index=knotAt(xy)
    if (index>=0) {
      const curve=displayedCurve(o)
      const y=pointHeight(curve,o.points[index],curve.knots[index])
      gesture={mode:e.shiftKey&&adjustable(o)&&!attachedEnd(o,index)?'height':'knot',xy,p:planePoint(ray,y),y,curve,o:structuredClone(o),before:snapshot(),index}
      pointIndex=index
      needsBuild=true
      inspect()
    } else {
      const hit=pick(ray)
      const before=snapshot()
      pointIndex=-1
      select(hit?.o.id??0,true)
      if (hit&&metro()) {
        const y=ray.origin[1]+ray.dir[1]*hit.t
        gesture={mode:'move',xy,p:planePoint(ray,y),y,before,o:structuredClone(hit.o)}
      } else if (hit) gesture={mode:'move',xy,p,before,o:structuredClone(hit.o)}
    }
  } else if (tool==='erase') {
    const hit=pick(ray)
    if (hit) {
      removeObject(hit.o.id)
    }
  } else {
    const o=proposal(ray,nextId)?.object
    if (!o||existingFlower(o)) {
      updatePointer()
      return
    }
    if (isPublic(o)&&!resolveMetro([...scene,o],undefined,o.id).places.some(r=>r.source?.id===o.id)){
      setHover(o)
      return
    }
    if ((o.type==='window'||o.type==='door')&&!acceptsOpening(o,derive([...scene,o]))) return
    nextId++
    justPlaced=xy
    setHover(null)
    change(()=>{
      scene.push(o)
      if(metro())setTool('select')
      select(o.id,metro()||isBuilding(o)||tool==='terrain')
    })
  }
  if (gesture) {
    snap=null
    gesture.pointerId=e.pointerId
    canvas.setPointerCapture(e.pointerId)
    canvas.classList.toggle('dragging',gesture.mode!=='stroke')
  }
  updatePointer()
})

function movePointer(e) {
  shiftHeld=e.shiftKey
  cursor=[e.clientX,e.clientY]
  updateGesture()
}

function updateGesture() {
  const xy=cursor
  if (justPlaced&&distance(xy,justPlaced)>=3) justPlaced=null
  if (!gesture) {
    updatePointer()
    return
  }
  const dx=xy[0]-gesture.xy[0],dy=xy[1]-gesture.xy[1]
  if (gesture.mode==='orbit') {
    camera.yaw=gesture.camera.yaw-dx*.008
    const low=camera.perspective?Math.asin(clamp((.24-camera.target[1])*.625/camera.scale,-.76,.19)):.19
    camera.pitch=clamp(gesture.camera.pitch+dy*.007,low,1.55)
    return
  }
  if (gesture.mode==='pan') {
    const base=gesture.camera
    if (camera.perspective&&!(metro()&&metroEditing())) {
      const offset=[-dx*Math.cos(base.yaw),dy,dx*Math.sin(base.yaw)]
      camera.target=add(base.target,mul(offset,2*base.scale/canvas.clientHeight))
      return
    }
    const a=rayGround(screenRay(canvas,base,...gesture.xy)),b=rayGround(screenRay(canvas,base,...xy))
    camera.target=add(base.target,point3(sub(a,b),0))
    return
  }
  const ray=screenRay(canvas,camera,...xy)
  const p=restrict(rayGround(ray))
  if (gesture.mode==='height') {
    if (Math.abs(dy)<3&&!preview) return
    const {o,index}=gesture
    const scale=Math.max(metro()?8:24,canvas.clientHeight*Math.cos(camera.pitch)/(2*camera.scale))
    const value=clamp(Math.round((pointValue(o,index)-dy/scale)*100)/100,...limits(o))
    preview={...o}
    setHeight(preview,index,value)
    const input=$('#object-point-height')
    if (input) {
      input.value=value
      input.parentElement.querySelector('output').textContent=value.toFixed(2)+' m'
    }
    needsBuild=true
    return
  }
  if (gesture.mode==='stroke') {
    const end=roadEnd(xy)
    const from=gesture.start
    const matches=tool!=='junction'&&from&&end&&from.o.id===end.o.id&&from.index===end.index
    const tip=end?.p??p
    const sampled=distance(p,gesture.points.at(-1))>.10
    if(sampled)gesture.points.push(p)
    const closing=!shiftHeld&&!from&&distance(xy,gesture.xy)<16
    if(sampled||gesture.straight!==shiftHeld||shiftHeld||closing!==gesture.closing||gesture.end!==end?.p){
      gesture.end=end?.p
      gesture.closing=closing
      gesture.straight=shiftHeld
      const start=gesture.points[0]
      const tolerance=metro()?1.25:tool==='wall'?.30:.18
      const raw=gesture.points.length>1?[...gesture.points.slice(0,-1),tip]:[start]
      const loop=closing?simplify([...raw.slice(0,-1),start],tolerance).slice(0,-1):[]
      const points=shiftHeld?(distance(start,tip)>.1?[start,tip]:[]):loop.length>=3?loop:simplify(raw,tolerance)
      draft=points.length<2?null:metro()?transit(nextId,tool,points,{width:metroWidths[tool]}):{id:nextId,type:tool,width:width[tool],...(tool==='wall'?wallOptions():{}),points}
      if(distance(xy,gesture.xy)<3&&loop.length<3)draft=null
      if(draft&&shiftHeld)draft.lines=[true]
      if(draft&&points===loop)draft.closed=true
      else if(draft&&tool==='junction')draft.joins=[from?.socket,end?.socket]
      else if(draft&&(from||end))draft=matches?null:extension(draft,from,end)
      needsBuild=true
    }
  } else if (Math.hypot(dx,dy)>3 || preview) {
    const {o}=gesture, delta=sub(metro()&&gesture.mode==='move'?planePoint(ray,gesture.y):p,gesture.p)
    if (gesture.mode==='knot') {
      const change=sub(planePoint(ray,gesture.y),gesture.p)
      const index=gesture.index,last=o.points.length-1
      preview={...o,points:o.points.map((q,i)=>i===index?restrict(add(q,change)):q)}
      if(o.type==='junction'&&!o.closed&&(index===0||index===last)){
        const hit=rampEnd(xy)
        preview.joins=o.joins?.slice()??[]
        preview.joins[index?1:0]=hit?.socket
        if(hit)preview.points[index]=hit.p
      }
      if(!o.closed&&last>=3&&(index===0||index===last)){
        const target=last-index,curve=gesture.curve,q=o.points[target]
        const screen=project(canvas,camera,point3(q,pointHeight(curve,q,curve.knots[target])))
        if(distance(localPointer(xy),screen)<16||distance(preview.points[index],q)<.13){
          preview.points.splice(index,1)
          if(o.heights)preview.heights=o.heights.filter((_,i)=>i!==index)
          if(o.lines&&index===0)preview.lines=[...o.lines.slice(1),o.lines[0]]
          preview.closed=true
        }
      }
    } else if (o.points) {
      const shift=delta.map((v,i)=>clamp(v,-bounds[i]+.28-Math.min(...o.points.map(p=>p[i])),
        bounds[i]-.28-Math.max(...o.points.map(p=>p[i]))))
      preview={...o,points:o.points.map(q=>add(q,shift))}
      if(o.type==='junction')delete preview.joins
    } else if (o.host) {
      const hit=o.type==='chimney'?pick(ray,{roof:true}):pick(ray,{surface:true,slopes:o.type==='window'})
      if (hit&&isBuilding(hit.o)) {
        preview=o.type==='chimney'?anchoredChimney(hit,o.id):
          anchoredOpening(hit,o)
      }
    } else {
      const q=restrict(add([o.x,o.z],delta))
      const [x,z]=o.type==='flower'?flowerCenter(q):q
      const candidate={...o,x,z}
      const aligned=metro()&&!shiftHeld&&attach(candidate,cityLayout().routes)
      snap=aligned?{object:aligned,target:'street'}:isBuilding(candidate)?alignBuilding(candidate):null
      preview=existingFlower(candidate)?null:snap?.object??candidate
    }
    needsBuild=true
  }
}
window.addEventListener('pointermove',e=>{
  if (camera.eye) return
  if (gesture?gesture.pointerId===e.pointerId:e.target===canvas) movePointer(e)
})

function endGesture(commit) {
  if (!gesture) return
  const done=gesture
  gesture=null
  canvas.classList.remove('dragging')
  const pending=draft??preview
  if(commit&&pending?.type==='junction'){
    const input=scene.filter(o=>o.id!==pending.id).concat(pending)
    const result=resolveLayout(input).routes.find(r=>r.id===pending.id)
    if(!result||result.problem){
      commit=false
      $('#instruction').textContent=result?.problem??'Draw a longer ramp.'
    }
  }
  if (commit&&draft?.points.length>1) {
    const o=draft
    change(()=>{
      if(o.id===nextId){
        nextId++
        scene.push(o)
      }else{
        const earlier=scene.find(t=>t.id===o.id)
        const oldRoute=corridor(earlier),newRoute=corridor(o)
        for(const t of scene)for(const link of t.joins??[]){
          if(link?.id!==o.id)continue
          const previous=atStation(oldRoute,link.u*oldRoute.length)
          const hit=nearest(previous.p,newRoute.points),i=hit.segment
          link.u=(newRoute.stations[i]+hit.t*(newRoute.stations[i+1]-newRoute.stations[i]))/newRoute.length
        }
        scene=scene.map(t=>t.id===o.id?o:t)
        pointIndex=-1
      }
      if(metro())setTool('select')
      select(o.id,metro())
      if (panel==='object') inspect()
    })
  }
  if (!commit&&['floors','height'].includes(done.mode)) inspect()
  if (commit&&isPublic(preview)&&!resolveMetro(scene.map(o=>o.id===preview.id?preview:o),undefined,preview.id).places.some(r=>r.source?.id===preview.id))preview=null
  if (commit&&preview?.host&&!acceptsOpening(preview,derive(scene.map(o=>o.id===preview.id?preview:o)))) preview=null
  if (commit&&preview&&JSON.stringify(preview)!==JSON.stringify(done.o)) {
    if(done.mode==='knot'&&preview.closed&&!done.o.closed)pointIndex=done.index===0?preview.points.length-1:0
    scene=scene.map(o=>o.id===preview.id?preview:o)
    pushHistory(done.before)
    inspect()
  }
  draft=null
  preview=null
  needsBuild=true
  updatePointer()
}
window.addEventListener('pointerup',e=>{
  if (gesture?.pointerId!==e.pointerId) return
  movePointer(e)
  endGesture(true)
})
window.addEventListener('pointercancel',e=>{
  if (gesture?.pointerId===e.pointerId) endGesture(false)
})
function updateShift(e) {
  if (e.key!=='Shift'||shiftHeld===e.shiftKey) return
  shiftHeld=e.shiftKey
  if (cursor&&(gesture?.mode==='stroke'||gesture?.mode==='move'&&(metro()||isBuilding(gesture.o)))) {
    updateGesture()
  } else updatePointer()
}
window.addEventListener('keydown',updateShift)
window.addEventListener('keyup',updateShift)
window.addEventListener('blur',()=>{
  shiftHeld=false
  endGesture(false)
  updatePointer()
})
canvas.addEventListener('pointerleave',()=>{
  cursor=null
  justPlaced=null
  updatePointer()
})
function zoomCamera(factor) {
  camera.scale=clamp(camera.scale*factor,metro()?1:4.5,Math.max(metro()?375:94,fitPlot(bounds,1.4)))
  updatePointer()
}

canvas.addEventListener('wheel',e=>{
  e.preventDefault()
  if (camera.eye) return
  zoomCamera(Math.exp(e.deltaY*.001))
},{passive:false})

function resetCamera() {
  nav.leave()
  camera.perspective=false
  activeRule=null
  if (plan) needsBuild=true
  plan=false
  Object.assign(camera,structuredClone(cameraDefaults))
  const aspect=canvasAspect()
  camera.scale=scene.length?Math.max(cameraDefaults.scale,28.5/Math.max(.6,aspect)):fitPlot(villageBounds,1.35)
  const entry=studies[preset]
  $('#scene').value=preset
  $('.viewport-name').textContent=entry?.camera?entry.name:'Village view'
  if (entry?.camera) {
    const [yaw,pitch,x,y,z,vertical,horizontal]=entry.camera
    Object.assign(camera,{yaw,pitch,target:[x,y,z],scale:Math.max(vertical,horizontal/aspect)})
  }
  if(metro())metroCamera(scene.length?'avenue':'plan')
  nav.refresh()
  updatePointer()
}

$('#rotate').onclick=()=>{camera.yaw+=Math.PI/4;updatePointer()}
$('#zoom-in').onclick=()=>zoomCamera(.8)
$('#zoom-out').onclick=()=>zoomCamera(1.25)
$('#home').onclick=resetCamera
const debug=inspector(canvas,(a,b,mode)=>change(()=>{
  const host=scene.find(o=>o.id===a)
  if(host){
    host.spaces??={}
    if(mode==='auto')delete host.spaces[b]
    else host.spaces[b]=mode
  }
}),p=>{
  nav.leave()
  if(!plan)metroCamera('plan')
  camera.target=point3(p,0)
  camera.scale=19
  activeRule=null
  updatePointer()
})
$('#slice').oninput=e=>{
  section=Number(e.target.value)
  $('#slice-value').textContent=section?section+' m':'Off'
}
$('#debug-tab').onclick=()=>{
  if(metro()&&!metroEditing()&&!camera.eye&&debug.channel()===0&&metroView!=='focus')metroCamera('plan')
  setPanel('debug')
}
$('#rules-tab').onclick=()=>setPanel('rules')
$('#object-tab').onclick=()=>setPanel('object')
$('#undo').onclick=()=>travelHistory(history,future)
$('#redo').onclick=()=>travelHistory(future,history)
snapToggle.addEventListener('change',updatePointer)
$('#placement-angle').addEventListener('input',e=>{
  placementRotation=Number(e.target.value)
  $('#angle-options output').textContent=`${placementRotation}°`
  updatePointer()
})
$('#placement-shape').addEventListener('change',e=>{
  towerShape=e.target.value
  updatePointer()
})
$('#placement-roof').addEventListener('change',e=>{
  placementRoof=e.target.checked
  updatePointer()
})
$('#tool-width').addEventListener('input',e=>{
  const sizes=metro()?metroWidths:width
  sizes[tool]=Number(e.target.value)
  $('#wall-finish').textContent=wallLabel(wallOptions())
  $('#tool-options output').textContent=`${(metro()?metroWidths:width)[tool].toFixed(2)} m`
})
$('#tool-height').addEventListener('input',e=>{
  $('#wall-options output').textContent=Number(e.target.value).toFixed(2)+' m'
  $('#wall-finish').textContent=wallLabel(wallOptions())
})
function loadScene(key) {
  setPanel('rules')
  change(()=>{
    preset=key
    scene=studies[key]?.make()??[]
    rich=true
    activeRule=null
    select(0)
    setTool('select')
    resetCamera()
  })
}
$('#scene').onchange=e=>loadScene(e.target.value)
$('#courtyard').onclick=()=>loadScene(preset)
$('#clear').onclick=()=>change(()=>{
  scene=[]
  rich=false
  select(0)
  setTool('select')
  resetCamera()
})
for(const b of document.querySelectorAll('[data-metro]'))b.onclick=()=>{
  nav.leave()
  setTool('select')
  select(0)
  metroCamera(b.dataset.metro)
  updatePointer()
}
$('#daylight').oninput=e=>{$('#metro-controls output').textContent=e.target.value+'%'}
$('#metro-pick').onchange=e=>{setTool('select');select(Number(e.target.value))}
window.addEventListener('keydown',e=>{
  if (e.target instanceof HTMLInputElement||e.target instanceof HTMLSelectElement) return
  if ((e.ctrlKey||e.metaKey)&&e.key.toLowerCase()==='z') {
    e.preventDefault()
    if (e.shiftKey) travelHistory(future,history)
    else travelHistory(history,future)
  } else if (e.key==='Escape') {
    if (gesture) endGesture(false)
    setTool('select')
    select(0)
  } else if ((e.key==='Delete'||e.key==='Backspace') && selection&&!gesture) {
    const o=selectedStroke()
    e.preventDefault()
    if (o&&pointIndex>=0) removePoint(o)
    else removeObject(selection)
  } else if (!e.altKey&&!e.ctrlKey&&!e.metaKey) {
    const direction={q:-15,e:15}[e.key.toLowerCase()]
    if(metro()&&direction&&!gesture){
      const o=scene.find(o=>o.id===selection)
      if(tool==='select'&&o&&!o.points)change(()=>{o.rotation=rotatePart(o.rotation,direction)})
      else metroTurn=rotatePart(metroTurn,direction)
      updatePointer()
      return
    }
    if (direction&&!gesture&&(tool==='house'||tool==='tower'||(tool==='select'&&scene.some(o=>isBuilding(o)&&o.id===selection)))) {
      e.preventDefault()
      rotateHouse(direction,tool==='select'?scene.find(o=>o.id===selection):null)
      return
    }
    const shortcuts=metro()?{v:'select',r:'street',h:'highway',m:'junction',t:'rail',b:'flats',p:'park',j:'plaza',x:'erase'}:{v:'select',h:'house',g:'tower',p:'path',w:'wall',f:'fence',r:'river',t:'terrain',d:'door',n:'window',c:'chimney',l:'lantern',i:'decor',b:'flower',x:'erase'}
    const key=shortcuts[e.key.toLowerCase()]
    if (key&&!gesture) setTool(key)
  }
})

function reportError(error) {
  $('#renderer-message').hidden=false
  $('#renderer-message').textContent=error.message
  $('#gpu-status').textContent='WebGPU unavailable'
  document.body.classList.remove('ready')
  renderer=null
}

function frame(now) {
  if (!renderer) return
  nav.tick(now)
  if (needsBuild) {
    needsBuild=false
    let current=preview?scene.map(o=>o.id===preview.id?preview:o):scene
    const pending=draft??hover
    if (pending) current=draft&&draft.id!==nextId?current.map(o=>o.id===draft.id?draft:o):[...current,pending]
    if (metro()) model=buildMetro(current,{selected:selection,preview:pending?.id??preview?.id,plan,quick:!!(draft||preview||hover||controlsStart)})
    else model=buildScene(current,{rich,kit:$('#kit').value,selected:tool==='select'?selection:0,preview:pending?.id??0})
    if(metro()&&current===scene)committedMetro=model.derived
    renderer.update(model)
    updateRules()
  }
  renderer.draw(camera,now*.001,studies[preset]?.season,section,metro()?(metroEditing()?0:.73):0,Number($('#daylight').value)/100,metro()&&metroEditing(),panel==='debug'?debug.channel():0)
  debug.draw(panel==='debug',model,camera,renderer.stats,scene,selection)
  updatePin()
  updateHandles()
  const status=$('#preview-status')
  const blocked=(hover&&!acceptsOpening(hover,model.derived))||model.derived.rejected?.some(r=>r.id===(preview??hover)?.type+'/'+(preview??hover)?.id)
  const branch=metro()&&model.derived.routes.find(r=>r.ends&&r.id===(draft??preview)?.id)
  let message=''
  if(branch?.problem)message=branch.problem
  else if(branch?.ends?.length)message='Ramp · '+branch.ends.map(e=>metroTools[e.host.type]+' '+e.host.id+' at '+e.y.toFixed(1)+' m').join(' / ')
  else if(gesture?.mode==='height'&&preview)message='Point '+(gesture.index+1)+' · '+pointValue(preview,gesture.index).toFixed(2)+' m'
  else if(blocked)message='No clearance'
  else if(snap)message=names[snap.target]+' snap · '+Math.round(snap.object.rotation)+'°'
  else if(duplicate)message='Already planted'
  else if(draft?.closed||preview?.closed&&!gesture?.o?.closed)message='Closed loop'
  else if(draft&&draft.id!==nextId)message='Extend '+metroTools[draft.type]+' · '+draft.id+(gesture?.straight?' · Straight line':'')
  else if(draft&&gesture?.straight)message='Straight line'
  else if(draft||hover)message=(metro()?metroTools[tool]:names[tool])+' preview'
  if (status.textContent!==message) status.textContent=message
  status.hidden=!message
  $('#snap-control').classList.toggle('snapped',!!snap)
  requestAnimationFrame(frame)
}

document.querySelectorAll('[data-icon]').forEach(paintIcon)
setTool(tool)
updateHistory()
resetCamera()
try {
  renderer=await createRenderer(canvas,reportError)
  $('#renderer-message').hidden=true
  $('#gpu-status').textContent='WebGPU running'
  document.body.classList.add('ready')
  requestAnimationFrame(frame)
} catch (error) {
  reportError(error)
}
