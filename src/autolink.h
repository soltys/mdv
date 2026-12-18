#ifndef MDV_AUTOLINK_H
#define MDV_AUTOLINK_H

#include "document.h"

/* GFM extended autolinks in the inline text doc->strings[text, text + n)
 * whose spans start at doc->spans[span_first]: bare http(s)://, www. and
 * email addresses become ST_LINK spans (www. gets http://, emails
 * mailto:). Text that is already a link, code or an image is left alone. */
void autolink_bare_urls(Document *doc, uint32_t text, uint32_t n, uint32_t span_first);

/* Turns the http(s) URLs of autolink blocks (YAML front matter) into link
 * spans that keep their syntax colour. Run after highlighting. */
void autolink_front_matter(Document *doc);

#endif
