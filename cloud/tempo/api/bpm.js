// Desk clock tempo lookup (Vercel serverless function).
//
//   GET /api/bpm?a=<artist>&t=<title>   ->   {"bpm": 92.5}   (0 if unknown)
//
// Looks the track up on Deezer (keyless; blocked in some countries, which is
// why the phone asks this server instead of Deezer directly). Cached a week.

async function dz(path) {
  const r = await fetch("https://api.deezer.com" + path);
  if (!r.ok) throw new Error(`deezer ${r.status}`);
  const j = await r.json();
  // Deezer reports quota and other errors as HTTP 200 with an "error" body:
  // a failure, so it goes to the uncached 502 rather than a cached "bpm 0"
  if (j && j.error) throw new Error(`deezer ${j.error.code || ""} ${j.error.message || ""}`.trim());
  return j;
}

module.exports = async (req, res) => {
  const a = String(req.query.a || "").slice(0, 120);
  const t = String(req.query.t || "").slice(0, 160);
  if (!t) return res.status(400).json({ error: "t (title) is required" });
  try {
    const queries = [`artist:"${a}" track:"${t}"`, `${a} ${t}`];
    let bpm = 0;
    for (const q of queries) {
      const s = await dz(`/search?q=${encodeURIComponent(q)}&limit=5`);
      for (const hit of s.data || []) {
        const tr = await dz(`/track/${hit.id}`);
        if (tr && tr.bpm > 30 && tr.bpm < 260) { bpm = tr.bpm; break; }
      }
      if (bpm) break;
    }
    res.setHeader("Cache-Control", "public, s-maxage=604800, max-age=86400");
    return res.status(200).json({ bpm });
  } catch (e) {
    return res.status(502).json({ error: "lookup failed", bpm: 0 });
  }
};
