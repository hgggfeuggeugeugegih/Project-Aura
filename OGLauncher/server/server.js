// Aura OG Fortnite - Backend + Dashboard Server
// Deploy free on: https://glitch.com  or  https://railway.app

const express = require('express');
const path    = require('path');
const fs      = require('fs');

const app  = express();
const PORT = process.env.PORT || 3000;

app.use(express.json());

// ── CORS (allow dashboard on any origin during dev) ───────────────────────────
app.use((req, res, next) => {
    res.setHeader('Access-Control-Allow-Origin', '*');
    res.setHeader('Access-Control-Allow-Methods', 'GET,POST,OPTIONS');
    res.setHeader('Access-Control-Allow-Headers', 'Content-Type');
    if (req.method === 'OPTIONS') return res.sendStatus(204);
    next();
});

// ── In-memory player registry ─────────────────────────────────────────────────
const activePlayers = new Map(); // id → { name, status, lastSeen }

function prunePlayers() {
    const now = Date.now();
    for (const [id, p] of activePlayers)
        if (now - p.lastSeen > 60000) activePlayers.delete(id);
}

// ── GET /players  →  { count: N } ────────────────────────────────────────────
app.get('/players', (_req, res) => {
    prunePlayers();
    res.json({ count: activePlayers.size });
});

// ── POST /heartbeat  { id, name, status } ────────────────────────────────────
app.post('/heartbeat', (req, res) => {
    const id     = req.body.id     || req.ip;
    const name   = req.body.name   || 'Player';
    const status = req.body.status || 'In Lobby';
    activePlayers.set(id, { name, status, lastSeen: Date.now() });
    prunePlayers();
    res.json({ ok: true, count: activePlayers.size });
});

// ── GET /friends?id=<self>  →  [{ name, status, online }] ────────────────────
app.get('/friends', (req, res) => {
    prunePlayers();
    const selfId = req.query.id || '';
    const result = [];

    for (const [id, p] of activePlayers) {
        if (id === selfId) continue;
        result.push({ name: p.name, status: p.status, online: true });
    }

    // Community fill — remove once you have real users
    const community = [
        { name: 'DropKing99',   status: 'In Game · OG Fortnite', online: true  },
        { name: 'VaultHunter',  status: 'In Lobby',              online: true  },
        { name: 'TilterTowers', status: 'Offline',               online: false },
        { name: 'BushCamper',   status: 'Offline',               online: false },
    ];
    const names = new Set(result.map(r => r.name));
    for (const c of community) if (!names.has(c.name)) result.push(c);

    res.json(result);
});

// ── GET /updates  →  [...] ───────────────────────────────────────────────────
const updates = [
    { date: '05/04/2026, 14:00', title: 'Chapter 5 Season 2 map live',  author: 'by Aura Team' },
    { date: '04/04/2026, 10:30', title: 'Purple UI theme shipped',       author: 'by Dev'       },
    { date: '03/04/2026, 09:00', title: 'Player count API online',       author: 'by Admin'     },
    { date: '02/04/2026, 18:00', title: 'Auto-updater system added',     author: 'by Dev'       },
];
app.get('/updates', (_req, res) => res.json(updates));

// ── GET /version  →  "1.0.0" ─────────────────────────────────────────────────
const currentVersion = '1.0.0';
app.get('/version', (_req, res) => res.send(currentVersion));

// ── GET /download/AuraLauncher.exe ───────────────────────────────────────────
// Place AuraLauncher.exe in OGLauncher/server/dist/
app.get('/download/AuraLauncher.exe', (_req, res) => {
    const exePath = path.join(__dirname, 'dist', 'AuraLauncher.exe');
    if (!fs.existsSync(exePath))
        return res.status(404).send('Exe not found. Copy AuraLauncher.exe into server/dist/');
    res.download(exePath, 'AuraLauncher.exe');
});

// ── POST /bot  { message }  →  { reply } ─────────────────────────────────────
const botRules = [
    { match: /install|download|get.*launcher/i,
      reply: 'To install Aura Launcher, click Download on the dashboard and run AuraLauncher.exe. No extra setup needed!' },
    { match: /update|version|outdated/i,
      reply: 'Run update.bat to auto-update. It checks the server for the latest version and replaces the exe automatically.' },
    { match: /play|launch|start.*game|game.*start/i,
      reply: 'Hit PLAY NOW on the Home tab inside the launcher. Make sure Fortnite is installed at the path shown in Settings.' },
    { match: /friend|online|player/i,
      reply: 'The Friends tab shows all players currently online on Aura OG. It refreshes every 30 seconds from the live backend.' },
    { match: /season|chapter/i,
      reply: 'We are running Chapter 5 Season 2 on the OG island. Drop in and enjoy the classic experience!' },
    { match: /server|down|offline|connect/i,
      reply: 'If the server shows offline, the backend may be restarting. Try again in 30 seconds or check the dashboard status.' },
    { match: /donate|support|money/i,
      reply: 'Support Aura OG by clicking Donate Now in the launcher or on the dashboard. Every donation keeps the servers alive!' },
    { match: /bug|crash|error|broken/i,
      reply: 'Sorry! Common fixes: re-run update.bat, check your game path in Settings, or restart the launcher.' },
    { match: /hello|hi|hey|sup/i,
      reply: "Hey! I'm the Aura support bot. Ask me anything about the launcher, installation, or the game!" },
    { match: /thank/i,
      reply: "You're welcome! Happy dropping. 🌟" },
];

app.post('/bot', (req, res) => {
    const msg = (req.body.message || '').trim();
    if (!msg) return res.json({ reply: "Say something and I'll help you out!" });
    for (const rule of botRules)
        if (rule.match.test(msg)) return res.json({ reply: rule.reply });
    res.json({ reply: "Not sure about that one. Try asking about installation, updates, playing, friends, or server status!" });
});

// ── Serve dashboard (index.html one level up from server/, inside OGLauncher/) 
const ROOT = path.join(__dirname, '..');
app.use(express.static(ROOT));
app.get('*', (_req, res) => {
    const idx = path.join(ROOT, 'index.html');
    fs.existsSync(idx) ? res.sendFile(idx) : res.status(404).send('index.html not found');
});

// ── Start ─────────────────────────────────────────────────────────────────────
app.listen(PORT, '0.0.0.0', () => {
    console.log(`Aura OG Server started`);
    console.log(`PORT     : ${PORT}`);
    console.log(`ROOT     : ${ROOT}`);
    console.log(`index    : ${path.join(ROOT,'index.html')} exists=${fs.existsSync(path.join(ROOT,'index.html'))}`);
});
