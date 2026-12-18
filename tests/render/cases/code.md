# Code, math and diagrams

```c
#include <stdio.h>

/* Highlighted with tree-sitter. */
int main(int argc, char **argv)
{
    printf("hello %d\n", argc);
    return 0;
}
```

```python
def greet(name: str) -> str:
    return f"Hello, {name}!"  # comment
```

Inline math $e^{i\pi} + 1 = 0$ and a display formula:

$$
\int_0^1 x^2\,dx = \frac{1}{3}
$$

```mermaid
graph LR
  A[Write] --> B{Render?}
  B -- yes --> C((Done))
  B -- no --> A
```

```mermaid
sequenceDiagram
  Alice->>Bob: Hello
  Bob-->>Alice: Hi
```
