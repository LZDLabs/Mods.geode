const owner="LZDLabs";
const repository="Mods.geode";
const branch="main";
const folder="mods";
const grid=document.querySelector("#mod-grid");
const search=document.querySelector("#mod-search");
const count=document.querySelector("#mod-count");
const year=document.querySelector("#year");
let mods=[];
if(year)year.textContent=new Date().getFullYear();

function formatSize(bytes){
  if(!Number.isFinite(bytes))return "";
  if(bytes<1024)return bytes+" B";
  if(bytes<1048576)return (bytes/1024).toFixed(0)+" KB";
  return (bytes/1048576).toFixed(1)+" MB";
}
function displayName(filename){
  return filename.replace(/\.geode$/i,"").replace(/[._-]+/g," ").replace(/\b\w/g,letter=>letter.toUpperCase());
}
function escapeText(value){
  return value.replace(/[&<>"']/g,char=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[char]));
}
function renderMods(){
  const term=search.value.trim().toLowerCase();
  const visible=mods.filter(mod=>mod.name.toLowerCase().includes(term));
  count.textContent=visible.length+(visible.length===1?" MOD AVAILABLE":" MODS AVAILABLE");
  if(!visible.length){
    grid.innerHTML='<div class="empty-state">No LZ releases yet. Check back soon.</div>';
    return;
  }
  grid.innerHTML=visible.map(mod=>`<article class="mod-card"><div class="card-top"><span class="file-icon">LZ</span><span class="file-size">${formatSize(mod.size)}</span></div><h3>${escapeText(mod.name)}</h3><p>An official LZ release for Geometry Dash.</p><div class="card-bottom"><span class="file-label">GEODE PACKAGE</span><a class="download-link" href="${mod.download}" download>Download ↗</a></div></article>`).join("");
}
async function loadMods(){
  try{
    const url=`https://api.github.com/repos/${owner}/${repository}/contents/${folder}?ref=${branch}`;
    const response=await fetch(url,{headers:{Accept:"application/vnd.github+json"}});
    if(!response.ok)throw new Error("Collection unavailable");
    const files=await response.json();
    mods=files.filter(file=>file.type==="file"&&file.name.toLowerCase().endsWith(".geode")).map(file=>({name:displayName(file.name),size:file.size,download:file.download_url})).sort((a,b)=>a.name.localeCompare(b.name));
    renderMods();
  }catch(error){
    count.textContent="COLLECTION UNAVAILABLE";
    grid.innerHTML='<div class="empty-state">The collection could not be loaded. Please try again later.</div>';
  }
}
if(search)search.addEventListener("input",renderMods);
if(grid&&search&&count)loadMods();
const navLinks=[...document.querySelectorAll(".nav-link")];
const sections=navLinks.map(link=>document.querySelector(link.getAttribute("href"))).filter(Boolean);
if("IntersectionObserver"in window){
  const observer=new IntersectionObserver(entries=>{
    entries.forEach(entry=>{
      if(entry.isIntersecting)navLinks.forEach(link=>link.classList.toggle("active",link.getAttribute("href")==="#"+entry.target.id));
    });
  },{rootMargin:"-25% 0px -60% 0px"});
  sections.forEach(section=>observer.observe(section));
}