export function extension(stroke,start,end){
  const link=start??end
  if(!link)return stroke
  const {o,index}=link
  const run=start?stroke.points.slice(1):stroke.points.slice(0,-1).reverse()
  const closes=start&&end&&start.o.id===end.o.id&&start.index!==end.index
  if(closes)run.pop()
  if(!run.length&&!closes)return null
  const append=(base,tail)=>index===0?[...tail.slice().reverse(),...base]:[...base,...tail]
  const points=append(o.points,run)
  if(closes&&points.length<3)return null
  const result={...o,points,closed:!!closes}
  if(o.lines||stroke.lines){
    const base=o.lines?.slice(0,o.points.length-1)??Array(o.points.length-1).fill(false)
    result.lines=append(base,run.map(()=>!!stroke.lines))
    if(closes)result.lines.push(!!stroke.lines)
  }
  if(o.heights)result.heights=append(o.heights,run.map(()=>o.heights[index]))
  return result
}
