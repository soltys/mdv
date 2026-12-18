#ifndef MDV_MERMAID_PARSE_H
#define MDV_MERMAID_PARSE_H

#include "mermaid_model.h"

/* Parses Mermaid source (the inside of a ```mermaid block). Supports
 * flowcharts (`graph` / `flowchart`), sequence diagrams
 * (`sequenceDiagram`), class diagrams (`classDiagram`) and Gantt charts
 * (`gantt`). Returns NULL for every other diagram type and for
 * text with nothing to draw; mdv then shows the source as code. Pure C,
 * safe on any thread. Statements it does not understand are skipped. */
MermaidDoc *mermaid_parse(const char *src, size_t len);

void mermaid_doc_free(MermaidDoc *doc);

#endif
