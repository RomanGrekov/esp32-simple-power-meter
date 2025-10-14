def convert_html_to_header(source_path, target_path):
    with open(source_path, "r", encoding="utf-8") as f:
        content = f.read()
    with open(target_path, "w", encoding="utf-8") as out:
        out.write('const char index_html[] PROGMEM = R"rawliteral(\n')
        out.write(content)
        out.write('\n)rawliteral";\n')

source = "data/index.html"
target = "src/index_html.h"

convert_html_to_header(source, target)
print(f"[embed_html] Embedded {source} -> {target}")