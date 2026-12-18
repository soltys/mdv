#ifndef MDV_HTML_H
#define MDV_HTML_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Whether t[0, n) starts with the tag <tag ...> (or <tag>, <tag/>);
 * case-insensitive. */
bool html_starts_with_tag(const char *t, size_t n, const char *tag);

/* For text that starts with an HTML tag: the heading level of <h1>...<h6>
 * (else 0), and whether the first tag says align="center" (or is <center>). */
void html_block_info(const char *t, size_t len, uint8_t *level, uint8_t *center);

/* How often `tag` (such as "<details" or "</div") occurs in t[0, len). */
size_t html_count_tag(const char *t, size_t len, const char *tag);

/* Code point of the named character reference name[0, n) (no & or ;),
 * 0 if unknown. Names are case-sensitive. */
uint32_t html_entity(const char *name, size_t n);

/* The value of attribute `name` in the HTML tag t[s, e): true and its range
 * [*vs, *ve) when present. */
bool html_attr(const char *t, uint32_t s, uint32_t e, const char *name, uint32_t *vs, uint32_t *ve);

/* The lower-case name of the tag t[s, e) (at most 11 bytes) and whether
 * it is a closing tag. */
void html_tag_name(const char *t, uint32_t s, uint32_t e, char name[12], bool *closing);

/* A plain pixel number attribute (width="120"), 0 if missing or not
 * pixels ("50%", "auto"). */
uint16_t html_number(const char *t, uint32_t s, uint32_t e, const char *attr);

/* "red", "#f00", "#ff0000", "rgb(255, 0, 0)": RGBA, 0 if not understood. */
uint32_t html_css_color(const char *v, size_t n);

#endif
