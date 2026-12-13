// Deezer API relay for foo_deezer_rank.
// Deezer answers based on the country a request comes from. Deploy this Worker with a US
// placement hint (see wrangler.toml) and set its URL in foobar2000 so lookups see the US catalog.
//
// Only read-only GET requests to the Deezer endpoints the component uses are forwarded.

const ALLOWED = ["/search", "/track/", "/album/", "/artist/", "/infos"];

export default {
  async fetch(request) {
    if (request.method !== "GET") return new Response("GET only", { status: 405 });
    const url = new URL(request.url);

    if (!ALLOWED.some((p) => url.pathname === p || url.pathname.startsWith(p))) {
      return new Response("not found", { status: 404 });
    }

    const target = "https://api.deezer.com" + url.pathname + url.search;
    const upstream = await fetch(target, { headers: { Accept: "application/json" } });
    return new Response(upstream.body, {
      status: upstream.status,
      headers: {
        "Content-Type": upstream.headers.get("Content-Type") || "application/json",
        "Cache-Control": "no-store",
      },
    });
  },
};
