#ifndef MDV_DIAGRAM_H
#define MDV_DIAGRAM_H

#include <stddef.h>

/* Diagram code blocks (```mermaid, ```plantuml, ```dot, ...): mdv draws
 * Mermaid flowcharts and sequence diagrams itself (mermaid_render.h), and
 * every diagram block also gets a link to a web page that draws it. Mermaid opens in
 * the mermaid.live editor, everything else as an SVG from kroki.io. The
 * source travels in the URL (zlib + base64url), nothing is uploaded. */

/* Name of the site that renders a code block with this info string
 * ("mermaid.live", "kroki.io"), NULL if it is not a diagram language. */
const char *diagram_site(const char *lang, size_t lang_len);

/* The URL that shows the diagram (SDL_free it), NULL if not a diagram. */
char *diagram_url(const char *lang, size_t lang_len, const char *code, size_t code_len);

#endif
