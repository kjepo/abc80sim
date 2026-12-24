/*
 * Service worker that adds the headers a page needs for SharedArrayBuffer
 * (threads), for web servers such as GitHub Pages where they can't be set.
 */
self.addEventListener("install", () => self.skipWaiting());
self.addEventListener("activate", (e) => e.waitUntil(self.clients.claim()));

self.addEventListener("fetch", (e) => {
    if (new URL(e.request.url).origin !== self.location.origin)
        return;
    e.respondWith(fetch(e.request).then((res) => {
        const headers = new Headers(res.headers);
        headers.set("Cross-Origin-Opener-Policy", "same-origin");
        headers.set("Cross-Origin-Embedder-Policy", "require-corp");
        const body = [204, 304].includes(res.status) ? null : res.body;
        return new Response(body, { status: res.status, statusText: res.statusText, headers });
    }));
});
