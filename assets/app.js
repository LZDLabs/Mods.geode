const owner = "LZDLabs";
const repository = "Mods.geode";
const branch = "main";
const folder = "mods";
const grid = document.querySelector("#mod-grid");
const search = document.querySelector("#mod-search");
const count = document.querySelector("#mod-count");
const year = document.querySelector("#year");
let mods = [];

year.textContent = new Date().getFullYear();

function formatSize(bytes) {
  if (!Number.isFinite(bytes)) return "";
  if (bytes < 1024) return bytes + " B";
  if (bytes < 1048576) return (bytes / 1024).toFixed(0) + " KB";
  return (bytes / 1048576).toFixed(1) + " MB";
}

function displayName(filename) {
  return filename.replace(/\.geode$/i, "").replace(/[._-]+/g, " ").replace(/\b\w/g, letter => letter.toUpperCase());
}

function renderMods() {
  const term = search.value.trim().toLowerCase();
  const visible = mods.filter(mod => mod.name.toLowerCase().includes(term));
  count.textContent = visible.length + (visible.length === 1 ? " MOD" : " MODS");

  if (!visible.length) {
    grid.innerHTML = '<div class="empty-state">No mods found. Check back soon.</div>';
    return;
  }

  grid.innerHTML = visible.map(mod => `
    <article class="mod-card">
      <div class="card-top">
        <span class="file-icon">LZ</span>
        <span class="file-size">${formatSize(mod.size)}</span>
      </div>
      <h3>${escapeText(mod.name)}</h3>
      <p>Official LZ release for Geometry Dash.</p>
      <div class="card-bottom">
        <span class="file-label">GEODE PACKAGE</span>
        <a class="download-link" href="${mod.download}" download>Download ↗</a>
      </div>
    </article>
  `).join("");
}

function escapeText(value) {
  return value.replace(/[&<>"']/g, char => ({
    "&": "&amp;",
    "<": "&lt;",
    ">": "&gt;",
    '"': "&quot;",
    "'": "&#39;"
  })[char]);
}

async function loadMods() {
  try {
    const url = `https://api.github.com/repos/${owner}/${repository}/contents/${folder}?ref=${branch}`;
    const response = await fetch(url, { headers: { Accept: "application/vnd.github+json" } });
    if (!response.ok) throw new Error("The mod folder is not available.");
    const files = await response.json();
    mods = files
      .filter(file => file.type === "file" && file.name.toLowerCase().endsWith(".geode"))
      .map(file => ({
        name: displayName(file.name),
        size: file.size,
        download: file.download_url
      }))
      .sort((a, b) => a.name.localeCompare(b.name));
    renderMods();
    if (!mods.length) grid.innerHTML = '<div class="empty-state">No releases yet. New LZ mods will appear here.</div>';
  } catch (error) {
    count.textContent = "CATALOGUE UNAVAILABLE";
    grid.innerHTML = '<div class="empty-state">The collection could not be loaded. Please try again later.</div>';
  }
}

search.addEventListener("input", renderMods);
loadMods();