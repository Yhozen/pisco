// SPDX-License-Identifier: GPL-2.0-or-later
export const isolation = {
  "Cross-Origin-Opener-Policy": "same-origin",
  "Cross-Origin-Embedder-Policy": "require-corp",

  "Cross-Origin-Resource-Policy": "same-origin",
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "strict-origin-when-cross-origin",
} as const;

export const withIsolation = (response: Response): Response => {
  const isolated = new Response(response.body, response);

  for (const [name, value] of Object.entries(isolation)) {
    isolated.headers.set(name, value);
  }

  return isolated;
};

export const plain = (status: number, text: string, extra: Record<string, string> = {}): Response =>
  new Response(text, {
    status,
    headers: { ...isolation, "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store", ...extra },
  });
