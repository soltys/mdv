/* Mermaid parsing (src/diagrams/mermaid_parse.c): what the parser keeps. */
#include "test.h"
#include "mermaid_parse.h"

static MermaidDoc *parse(const char *s) { return mermaid_parse(s, strlen(s)); }

void test_mermaid(void)
{
    MermaidDoc *d = parse("graph LR\n  A[Start] --> B{Ok?}\n  B -- yes --> C((Done))\n  B -.-> A\n");
    CHECK(d != NULL);
    if (d) {
        CHECK_INT(d->kind, MERMAID_FLOWCHART);
        CHECK_INT(d->flow.dir, MERMAID_LR);
        CHECK_INT(d->flow.nodes.n, 3);
        CHECK_INT(d->flow.edges.n, 3);
        CHECK_STR(d->flow.nodes.v[0].label, "Start");
        CHECK_INT(d->flow.nodes.v[1].shape, MERMAID_DIAMOND);
        CHECK_INT(d->flow.nodes.v[2].shape, MERMAID_CIRCLE);
        CHECK_STR(d->flow.edges.v[1].label, "yes");
        CHECK_INT(d->flow.edges.v[2].line, MERMAID_DOTTED);
        mermaid_doc_free(d);
    }

    d = parse("sequenceDiagram\n  Alice->>Bob: Hi\n  Bob-->>Alice: Hello\n  Note over Alice: thinks\n");
    CHECK(d != NULL);
    if (d) {
        CHECK_INT(d->kind, MERMAID_SEQUENCE);
        CHECK_INT(d->seq.actors.n, 2);
        CHECK_INT(d->seq.events.n, 3);
        mermaid_doc_free(d);
    }

    d = parse("classDiagram\n  Animal <|-- Duck\n  class Duck {\n    +swim()\n  }\n");
    CHECK(d != NULL);
    if (d) {
        CHECK_INT(d->kind, MERMAID_CLASSES);
        CHECK_INT(d->flow.nodes.n, 2);
        mermaid_doc_free(d);
    }

    /* Diagram types mdv does not draw, and nothing at all: NULL (shown as code). */
    CHECK(parse("pie title Pets\n  \"Dogs\" : 386\n") == NULL);
    CHECK(parse("") == NULL);
    CHECK(parse("graph TD\n") == NULL);
}
