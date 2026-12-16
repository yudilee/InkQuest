const STARTERS = [
  { name: 'Hacker News', url: 'https://hnrss.org/frontpage' },
  { name: 'NPR News', url: 'https://feeds.npr.org/1001/rss.xml' },
  { name: 'BBC World', url: 'https://feeds.bbci.co.uk/news/world/rss.xml' },
  { name: 'Ars Technica', url: 'https://feeds.arstechnica.com/arstechnica/index' },
  { name: 'The Verge', url: 'https://www.theverge.com/rss/index.xml' },
  { name: 'Antara News', url: 'https://www.antaranews.com/rss/terkini.xml' },
  { name: 'Republika', url: 'https://www.republika.co.id/rss' },
  { name: 'Tempo', url: 'https://rss.tempo.co/nasional' },
];

let feeds = [];
let editIndex = -1;

function esc(s) {
  return String(s).replace(/[&<>"']/g, c => ({ '&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;' }[c]));
}

function renderFeeds() {
  const box = document.getElementById('feedList');
  if (!feeds.length) {
    box.innerHTML = '<p>No feeds configured yet.</p>';
    return;
  }
  box.innerHTML = feeds.map((f, i) => `
    <div class="rss-row">
      <div class="rss-info">
        <div class="rss-title">${esc(f.name)}</div>
        <div class="rss-url">${esc(f.url)}</div>
        <div class="rss-meta">${f.unread || 0} unread / ${f.total || 0} cached &bull; max=${f.max || 20}, full=${f.full ? 'yes' : 'no'}, keep=${f.keep || 7}d
          ${f.error && f.error !== 'OK' ? `<span class="rss-err"> &bull; ! ${esc(f.error)}</span>` : ''}
        </div>
      </div>
      <div class="rss-row-btns">
        <button type="button" onclick="moveFeed(${i},-1)">&#9650;</button>
        <button type="button" onclick="moveFeed(${i},1)">&#9660;</button>
        <button type="button" onclick="editFeed(${i})">Edit</button>
        <button type="button" onclick="delFeed(${i})">Del</button>
      </div>
    </div>
  `).join('');
}

function moveFeed(i, d) {
  const j = i + d;
  if (j < 0 || j >= feeds.length) return;
  [feeds[i], feeds[j]] = [feeds[j], feeds[i]];
  renderFeeds();
}

function editFeed(i) {
  const f = feeds[i];
  editIndex = i;
  document.getElementById('feedName').value = f.name;
  document.getElementById('feedUrl').value = f.url;
  document.getElementById('feedMax').value = String(f.max || 20);
  document.getElementById('feedFull').checked = !!f.full;
  document.getElementById('feedKeep').value = String(f.keep || 7);
  document.getElementById('addBtn').textContent = 'Update Feed';
}

function delFeed(i) {
  feeds.splice(i, 1);
  if (editIndex === i) editIndex = -1;
  renderFeeds();
}

async function saveFeeds() {
  const lines = feeds.map(f => `${f.name.replace(/\|/g,' ')}|${f.url}|max=${f.max||20},full=${f.full?1:0},keep=${f.keep||7}`).join('\n') + '\n';
  const body = new URLSearchParams({ feeds: lines });
  const r = await fetch('/api/rss/feeds', { method: 'POST', body });
  if (!r.ok) { showWebAlert('Failed to save feeds'); return; }
  showWebToast('Saved ' + feeds.length + ' feeds to /rss/feeds.txt');
}

async function loadFeeds() {
  try {
    const r = await fetch('/api/rss/feeds');
    const data = await r.json();
    feeds = data.feeds || [];
    renderFeeds();
  } catch (e) {
    document.getElementById('feedList').textContent = 'Failed to load feeds.';
  }
}

document.getElementById('addFeedForm').addEventListener('submit', e => {
  e.preventDefault();
  const item = {
    name: document.getElementById('feedName').value.trim(),
    url: document.getElementById('feedUrl').value.trim(),
    max: parseInt(document.getElementById('feedMax').value, 10) || 20,
    full: document.getElementById('feedFull').checked ? 1 : 0,
    keep: parseInt(document.getElementById('feedKeep').value, 10) || 7,
    total: 0, unread: 0, error: ''
  };
  if (editIndex >= 0) {
    item.total = feeds[editIndex].total || 0;
    item.unread = feeds[editIndex].unread || 0;
    feeds[editIndex] = item;
    editIndex = -1;
    document.getElementById('addBtn').textContent = 'Add Feed';
  } else {
    feeds.push(item);
  }
  e.target.reset();
  document.getElementById('feedFull').checked = true;
  renderFeeds();
});

document.getElementById('saveAllBtn').addEventListener('click', saveFeeds);

document.getElementById('opmlInput').addEventListener('change', async e => {
  const file = e.target.files[0];
  if (!file) return;
  const text = await file.text();
  const doc = new DOMParser().parseFromString(text, 'text/xml');
  let added = 0;
  doc.querySelectorAll('outline[xmlUrl]').forEach(el => {
    const url = el.getAttribute('xmlUrl');
    const name = el.getAttribute('title') || el.getAttribute('text') || url;
    if (url && !feeds.some(f => f.url === url)) {
      feeds.push({ name, url, max: 20, full: 1, keep: 7, total: 0, unread: 0, error: '' });
      added++;
    }
  });
  renderFeeds();
  showWebToast('Imported ' + added + ' feeds from OPML (click Save Changes)');
  e.target.value = '';
});

document.getElementById('exportOpmlBtn').addEventListener('click', () => {
  const items = feeds.map(f => `    <outline type="rss" text="${esc(f.name)}" title="${esc(f.name)}" xmlUrl="${esc(f.url)}"/>`).join('\n');
  const opml = `<?xml version="1.0" encoding="UTF-8"?>\n<opml version="2.0"><head><title>CrossInk RSS</title></head><body>\n${items}\n</body></opml>`;
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([opml], { type: 'text/xml' }));
  a.download = 'crossink-feeds.opml';
  a.click();
});

const cat = document.getElementById('starterList');
STARTERS.forEach(s => {
  const b = document.createElement('button');
  b.type = 'button';
  b.textContent = '+ ' + s.name;
  b.onclick = () => {
    if (!feeds.some(f => f.url === s.url)) {
      feeds.push({ name: s.name, url: s.url, max: 20, full: 1, keep: 7, total: 0, unread: 0, error: '' });
      renderFeeds();
    }
  };
  cat.appendChild(b);
});

loadFeeds();
