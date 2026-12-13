# Deezer relay (Cloudflare Worker)

Deezer's API filters results by the country the request comes from. Tracks that aren't licensed there are hidden from search, and ISRC lookups return the local version, often a compilation with a much lower rank.

This Worker forwards the component's Deezer requests from Cloudflare's US East location, so the component sees the US catalog.

## Deploy

```
cd relay
npx wrangler deploy
```

That prints a URL like `https://deezer-relay.<your-subdomain>.workers.dev`. Paste it into foobar2000:
Preferences > Advanced > Tools > Deezer Rank > Deezer relay URL.

Check it: open `<relay URL>/infos` in a browser. `country_iso` should say `US`. The results window title also shows the region after each lookup.

It only forwards read-only GET requests to the Deezer endpoints the component uses. The free Workers plan (100,000 requests a day) is plenty.
