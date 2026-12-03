# Tempo lookup (optional)

The ring's **song** effect follows the song's structure from its synced
lyrics. With a tempo it also pulses on the beat. The phone gets the tempo from
this small function, which looks the track up on Deezer (keyless). Deezer is
blocked in some countries, which is why the phone asks a server you run rather
than Deezer directly. Without it the effect still works, just without the beat.

## Deploy (once)

```sh
npm i -g vercel          # or: npx vercel
cd cloud/tempo
vercel deploy --prod     # log in when asked; accept the defaults
```

Vercel prints a URL like `https://deskclock-tempo-xyz.vercel.app`. In the app,
**Settings → Music → Tempo server**, enter that address.

Test it in a browser:
`https://<your-app>.vercel.app/api/bpm?a=Daft%20Punk&t=One%20More%20Time`
→ `{"bpm":123}` (0 when unknown).

Only the artist and title of the song that's playing are sent, and answers
are cached for a week by Vercel's CDN, so the free tier is plenty.
