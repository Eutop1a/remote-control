const $ = (id) => document.getElementById(id);

let clients = [];
let selectedId = null;

async function api(method, path, body) {
  const options = { method, headers: {} };
  if (body !== undefined) {
    options.headers['Content-Type'] = 'application/json';
    options.body = JSON.stringify(body);
  }
  const res = await fetch(path, options);
  const data = await res.json().catch(() => ({}));
  if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
  return data;
}

function setStatus(running) {
  const badge = $('serverStatus');
  badge.className = `status-pill ${running ? 'online' : 'offline'}`;
  badge.querySelector('.status-text').textContent = running ? '运行中' : '未启动';
  $('sideDot').classList.toggle('on', running);
  $('startBtn').disabled = running;
  $('stopBtn').disabled = !running;
}

function appendOutput(text) {
  const el = $('output');
  el.textContent += (el.textContent ? '\n' : '') + text;
  el.scrollTop = el.scrollHeight;
}

function appendLog(text) {
  const el = $('log');
  el.textContent += (el.textContent ? '\n' : '') + text;
  el.scrollTop = el.scrollHeight;
}

function renderClients(rows) {
  clients = rows || [];
  const list = $('clientRows');
  list.innerHTML = '';
  const onlineCount = clients.filter((c) => c.online).length;
  $('clientCount').textContent = String(clients.length);
  $('onlineCount').textContent = String(onlineCount);

  if (!clients.length) {
    const empty = document.createElement('div');
    empty.className = 'empty-state';
    empty.innerHTML =
      '<svg viewBox="0 0 24 24" width="34" height="34" fill="none" stroke="currentColor" stroke-width="1.4"><rect x="3" y="4" width="18" height="14" rx="2"/><path d="M8 21h8M12 18v3"/></svg>' +
      '<span>暂无客户端连接</span>';
    list.appendChild(empty);
    return;
  }

  clients.forEach((c) => {
    const card = document.createElement('div');
    card.className = 'device' + (c.id === selectedId ? ' selected' : '');
    const initial = (c.pcName || '?').trim().charAt(0).toUpperCase();
    const avatar = document.createElement('div');
    avatar.className = 'device-avatar';
    avatar.textContent = initial;
    const info = document.createElement('div');
    info.className = 'device-info';
    const name = document.createElement('div');
    name.className = 'device-name';
    name.textContent = c.pcName || `客户端 ${c.id}`;
    const meta = document.createElement('div');
    meta.className = 'device-meta';
    meta.textContent = `${c.userName || '-'} · ${c.ip || '-'} · #${c.id}`;
    info.appendChild(name);
    info.appendChild(meta);
    const state = document.createElement('div');
    state.className = 'device-state ' + (c.online ? 'online' : 'offline');
    state.innerHTML = `<span class="dot"></span><span>${c.online ? '在线' : '离线'}</span>`;
    card.appendChild(avatar);
    card.appendChild(info);
    card.appendChild(state);
    card.onclick = () => selectClient(c.id);
    list.appendChild(card);
  });
}

function selectClient(id) {
  selectedId = id;
  const c = clients.find((x) => x.id === id);
  $('sessionTitle').textContent = c ? `${c.pcName} · ${c.ip}` : `客户端 ${id}`;
  $('sessionStat').textContent = c ? `#${c.id}` : '—';

  const enabled = !!(c && c.online);
  ['cmdBtn', 'uploadBtn', 'downloadBtn', 'screenshotBtn', 'disconnectBtn', 'terminateBtn']
    .forEach((btn) => { $(btn).disabled = !enabled; });

  renderClients(clients);
  appendOutput(`[${new Date().toLocaleTimeString()}] 已选择客户端 #${id}`);
}

function baseName(path) {
  return String(path).split(/[\\/]/).pop();
}

function handleEvent(ev) {
  if (ev.type === 'clients') {
    renderClients(ev.clients);
  } else if (ev.type === 'log') {
    appendLog(ev.message);
  } else if (ev.type === 'status') {
    setStatus(ev.message === 'running');
  } else if (ev.type === 'command') {
    const name = ev.action || '操作';
    appendOutput(`[${ev.time}] ${name} ${ev.ok ? '成功' : '失败'} - ${ev.detail || ''}`);
    if (ev.output) appendOutput(ev.output);
    if (ev.path) {
      const file = baseName(ev.path);
      if (ev.action === 'screenshot') {
        $('screenshot').src = `/files/screenshot/${encodeURIComponent(file)}`;
      }
      if (ev.action === 'download') {
        $('downloadLink').innerHTML =
          `<a href="/files/download/${encodeURIComponent(file)}" download>下载文件：${file}</a>`;
      }
    }
  }
}

async function sendCommand(action, args, confirmText) {
  if (selectedId === null) return alert('请先选择客户端。');
  if (confirmText && !confirm(confirmText)) return;
  try {
    await api('POST', '/api/command', { clientId: selectedId, action, args: args || {} });
  } catch (e) {
    appendOutput(`[${new Date().toLocaleTimeString()}] 请求失败：${e.message}`);
  }
}

$('startBtn').onclick = async () => {
  const host = $('host').value.trim() || '127.0.0.1';
  const port = parseInt($('port').value, 10) || 65533;
  if (host !== '127.0.0.1' && host !== 'localhost') {
    if (!confirm(`实验版默认只监听 127.0.0.1。\n继续监听 ${host} 表示你确认目标网络仅限授权实验环境。是否继续？`)) return;
  }
  try {
    await api('POST', '/api/start', { host, port });
  } catch (e) {
    alert(`启动失败：${e.message}`);
  }
};

$('stopBtn').onclick = async () => {
  try {
    await api('POST', '/api/stop', {});
  } catch (e) {
    alert(`停止失败：${e.message}`);
  }
};

$('cmdBtn').onclick = () => {
  const command = $('cmdInput').value.trim();
  if (!command) return alert('请输入命令。');
  sendCommand('cmd', { command }, `确定在客户端 #${selectedId} 执行：\n${command}`);
};

$('uploadBtn').onclick = async () => {
  const file = $('uploadFile').files[0];
  if (!file) return alert('请选择本地文件。');
  const remotePath = $('remoteUploadPath').value.trim();
  if (!remotePath) return alert('请输入客户端目标路径。');

  const form = new FormData();
  form.append('file', file);
  try {
    const res = await fetch('/api/upload-local', { method: 'POST', body: form });
    const data = await res.json();
    if (!res.ok) throw new Error(data.error || '上传到本地失败');
    await sendCommand('upload',
      { localPath: data.path, remotePath },
      `确定上传 ${file.name} 到客户端 #${selectedId} 的 ${remotePath}？`);
  } catch (e) {
    appendOutput(`[${new Date().toLocaleTimeString()}] 上传失败：${e.message}`);
  }
};

$('downloadBtn').onclick = () => {
  const remotePath = $('remoteDownloadPath').value.trim();
  if (!remotePath) return alert('请输入客户端文件路径。');
  sendCommand('download',
    { remotePath, saveName: baseName(remotePath) },
    `确定从客户端 #${selectedId} 下载 ${remotePath}？`);
};

$('screenshotBtn').onclick = () => {
  sendCommand('screenshot', {}, `确定请求客户端 #${selectedId} 截图？`);
};

$('disconnectBtn').onclick = () => {
  sendCommand('disconnect', {}, `确定结束客户端 #${selectedId} 当前会话？客户端将重新连接。`);
};

$('terminateBtn').onclick = () => {
  sendCommand('terminate', {},
    `警告：将终止客户端 #${selectedId} 进程。\n实验室安全版不会删除任何文件。是否继续？`);
};

async function init() {
  try {
    const status = await api('GET', '/api/status');
    setStatus(status.running);
    $('host').value = status.host || '127.0.0.1';
    $('port').value = status.port || 65533;
  } catch (e) {
    appendOutput(`状态读取失败：${e.message}`);
  }
  try {
    renderClients(await api('GET', '/api/clients'));
  } catch (e) {
    appendOutput(`客户端列表读取失败：${e.message}`);
  }

  const source = new EventSource('/api/events');
  source.onmessage = (e) => {
    try { handleEvent(JSON.parse(e.data)); } catch (_) { /* ignore malformed event */ }
  };
}

// 左侧导航切换
function switchTab(tab) {
  document.querySelectorAll('.nav-item').forEach((b) => {
    b.classList.toggle('active', b.dataset.tab === tab);
  });
  document.querySelectorAll('.page').forEach((p) => {
    p.classList.toggle('active', p.id === `page-${tab}`);
  });
}
document.querySelectorAll('.nav-item').forEach((b) => {
  b.onclick = () => switchTab(b.dataset.tab);
});
$('gotoConsole').onclick = () => switchTab('console');

init();
