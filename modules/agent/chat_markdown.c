#include "chat_markdown.h"

#include <limits.h>
#include <md4c.h>
#include <raylib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIST_INDENT 3
#define QUOTE_INDENT 2
#define TABLE_CELL_MIN 6
#define TABLE_GUTTER 3
#define TAB_COLUMNS 4
#define REPLACEMENT_CHAR 0xFFFD
#define YAML_FENCE "---"
#define YAML_END "..."
#define UTF8_BOM "\xef\xbb\xbf"

typedef struct { int cp; unsigned style; } Cell;
typedef struct { size_t start, end; MD_ALIGN align; } Table_Cell;
typedef struct { unsigned next; bool ordered; } List;
typedef struct {
    Aids_Array *out;
    Aids_Array text, lists, spans, table;
    int columns, row, quote, prefix;
    unsigned table_columns, style;
    bool gap, code, heading, table_header, in_cell;
} Layout;

static bool glyph(Layout *l, int col, int row, int cp, unsigned style) {
    Markdown_Glyph g = {.codepoint = cp, .column = col, .row = row, .style = style};
    return aids_array_append(l->out, &g) == AIDS_OK;
}

static bool cell(Layout *l, int cp) {
    unsigned style = l->style | (l->code ? MARKDOWN_CODE : 0) |
                     (l->heading ? MARKDOWN_HEADING | MARKDOWN_STRONG : 0) |
                     (l->table_header ? MARKDOWN_STRONG : 0);
    Cell c = {cp, style};
    return aids_array_append(&l->text, &c) == AIDS_OK;
}

static void before_row(Layout *l) {
    if (l->gap && l->row) ++l->row;
    l->gap = false;
}

static int indent(const Layout *l, size_t depth) {
    size_t width = (size_t)l->quote * QUOTE_INDENT + depth * LIST_INDENT;
    int limit = l->columns / 2;
    return width < (size_t)limit ? (int)width : limit;
}

static bool decoration(Layout *l, int row, bool code, int left) {
    for (int q = 0; q < l->quote && q * QUOTE_INDENT < left; ++q) {
        if (!glyph(l, q * QUOTE_INDENT, row, '|', MARKDOWN_DIM | MARKDOWN_DECORATION)) return false;
    }
    return !code || glyph(l, left, row, 0, MARKDOWN_CODE_ROW);
}

// Find a word boundary when possible. Code always wraps at the column limit.
static size_t wrap(const Cell *cells, size_t start, size_t end, int width, bool code, size_t *next) {
    size_t stop = end - start > (size_t)width ? start + (size_t)width : end;
    if (!code && stop < end && cells[stop].cp != ' ') {
        size_t split = stop;
        while (split > start && cells[split - 1].cp != ' ') --split;
        if (split > start + 1) stop = split;
    }
    *next = stop;
    if (!code && stop < end) {
        while (*next < end && cells[*next].cp == ' ') ++*next;
        while (stop > start && cells[stop - 1].cp == ' ') --stop;
    }
    return stop;
}

static bool draw_cells(Layout *l, const Cell *cells, size_t start, size_t end, int col, int row) {
    for (; start < end; ++start, ++col) {
        if (!glyph(l, col, row, cells[start].cp, cells[start].style)) return false;
    }
    return true;
}

static bool flush(Layout *l, bool empty) {
    if (!l->text.count && !empty) return true;
    before_row(l);
    const Cell *cells = (const Cell *)l->text.items;
    int left = indent(l, l->lists.count);
    int col = l->prefix >= 0 ? l->prefix : left;
    for (size_t at = 0;;) {
        if (!decoration(l, l->row, l->code, left)) return false;
        size_t next, end = wrap(cells, at, l->text.count, l->columns - col, l->code, &next);
        if (!draw_cells(l, cells, at, end, col, l->row++)) return false;
        if (next >= l->text.count) break;
        if (end > at) {
            Markdown_Glyph *last = (Markdown_Glyph *)l->out->items + l->out->count - 1;
            last->style |= next > end ? MARKDOWN_WRAP | MARKDOWN_WRAP_SPACE : MARKDOWN_WRAP;
        }
        at = next;
        col = left;
    }
    l->prefix = -1;
    l->text.count = 0;
    return true;
}

static int compare_glyphs(const void *a, const void *b) {
    const Markdown_Glyph *left = a, *right = b;
    if (left->row != right->row) return left->row - right->row;
    return left->column - right->column;
}

static bool table_row(Layout *l) {
    before_row(l);
    size_t start = l->out->count;
    const Table_Cell *table = (const Table_Cell *)l->table.items;
    const Cell *cells = (const Cell *)l->text.items;
    int left = indent(l, l->lists.count), available = l->columns - left;
    int slots = (available + TABLE_GUTTER) / (TABLE_CELL_MIN + TABLE_GUTTER);
    if (slots < 1) slots = 1;
    if ((unsigned)slots > l->table_columns) slots = (int)l->table_columns;
    if (!slots) return false;
    int width = (available - (slots - 1) * TABLE_GUTTER) / slots;
    for (size_t i = 0; i < l->table.count;) {
        int bottom = l->row + 1;
        for (int slot = 0; slot < slots && i < l->table.count; ++slot, ++i) {
            Table_Cell c = table[i];
            int col = left + slot * (width + TABLE_GUTTER), row = l->row;
            for (size_t at = c.start;;) {
                size_t next, end = wrap(cells, at, c.end, width, false, &next);
                int spare = width - (int)(end - at);
                int pad = c.align == MD_ALIGN_RIGHT ? spare : c.align == MD_ALIGN_CENTER ? spare / 2 : 0;
                if (!draw_cells(l, cells, at, end, col + pad, row++)) return false;
                if (next == c.end) break;
                at = next;
            }
            if (row > bottom) bottom = row;
        }
        for (int row = l->row; row < bottom; ++row) {
            if (!decoration(l, row, false, left)) return false;
            for (int slot = 1; slot < slots; ++slot) {
                if (!glyph(l, left + slot * (width + TABLE_GUTTER) - 2, row, '|', MARKDOWN_DIM)) return false;
            }
        }
        l->row = bottom;
    }
    l->text.count = l->table.count = 0;
    if (l->out->count > start) {
        qsort((Markdown_Glyph *)l->out->items + start, l->out->count - start,
              sizeof(Markdown_Glyph), compare_glyphs);
    }
    bool separate = l->table_header || (slots == 1 && l->table_columns > 1);
    return !separate || glyph(l, left, l->row++, 0, MARKDOWN_RULE);
}

static int enter_block(MD_BLOCKTYPE type, void *detail, void *context) {
    Layout *l = context;
    switch (type) {
    case MD_BLOCK_QUOTE:
        if (!flush(l, false)) return 1;
        l->gap = true;
        ++l->quote;
        break;
    case MD_BLOCK_UL:
    case MD_BLOCK_OL: {
        if (!flush(l, false)) return 1;
        if (!l->lists.count) l->gap = true;
        List list = {.ordered = type == MD_BLOCK_OL};
        if (list.ordered) list.next = ((MD_BLOCK_OL_DETAIL *)detail)->start;
        return aids_array_append(&l->lists, &list) != AIDS_OK;
    }
    case MD_BLOCK_LI: {
        if (!flush(l, false)) return 1;
        List *list = (List *)l->lists.items + l->lists.count - 1;
        const MD_BLOCK_LI_DETAIL *item = detail;
        char ordinal[sizeof(unsigned) * CHAR_BIT + 3];
        const char *mark = "- ";
        if (list->ordered) {
            snprintf(ordinal, sizeof ordinal, "%u. ", list->next++);
            mark = ordinal;
        }
        if (item->is_task) mark = item->task_mark == ' ' ? "[ ] " : "[x] ";
        l->prefix = indent(l, l->lists.count - 1);
        unsigned style = l->style;
        l->style |= MARKDOWN_DIM;
        for (; *mark; ++mark) if (!cell(l, *mark)) return 1;
        l->style = style;
        break;
    }
    case MD_BLOCK_HR:
        before_row(l);
        if (!glyph(l, indent(l, l->lists.count), l->row++, 0, MARKDOWN_RULE)) return 1;
        l->gap = true;
        break;
    case MD_BLOCK_H:
    case MD_BLOCK_CODE:
    case MD_BLOCK_TABLE:
        // Do not mix the list marker with a code block or table row.
        if (!flush(l, false)) return 1;
        l->gap = true;
        if (type == MD_BLOCK_H) l->heading = true;
        else if (type == MD_BLOCK_CODE) l->code = true;
        else l->table_columns = ((MD_BLOCK_TABLE_DETAIL *)detail)->col_count;
        break;
    case MD_BLOCK_THEAD:
        l->table_header = true;
        break;
    case MD_BLOCK_TD:
    case MD_BLOCK_TH: {
        l->in_cell = true;
        Table_Cell c = {.start = l->text.count, .align = ((MD_BLOCK_TD_DETAIL *)detail)->align};
        return aids_array_append(&l->table, &c) != AIDS_OK;
    }
    default: break;
    }
    return 0;
}

static int leave_block(MD_BLOCKTYPE type, void *detail, void *context) {
    (void)detail;
    Layout *l = context;
    switch (type) {
    case MD_BLOCK_DOC:
    case MD_BLOCK_LI:
        return !flush(l, false);
    case MD_BLOCK_P:
    case MD_BLOCK_QUOTE:
    case MD_BLOCK_H:
    case MD_BLOCK_CODE:
        if (!flush(l, false)) return 1;
        if (type == MD_BLOCK_QUOTE) --l->quote;
        l->heading = l->code = false;
        l->gap = true;
        break;
    case MD_BLOCK_UL:
    case MD_BLOCK_OL:
        if (!--l->lists.count) l->gap = true;
        break;
    case MD_BLOCK_TD:
    case MD_BLOCK_TH:
        ((Table_Cell *)l->table.items)[l->table.count - 1].end = l->text.count;
        l->in_cell = false;
        break;
    case MD_BLOCK_TR: return !table_row(l);
    case MD_BLOCK_THEAD: l->table_header = false; break;
    case MD_BLOCK_TABLE: l->gap = true; break;
    default: break;
    }
    return 0;
}

static int enter_span(MD_SPANTYPE type, void *detail, void *context) {
    (void)detail;
    Layout *l = context;
    if (aids_array_append(&l->spans, &l->style) != AIDS_OK) return 1;
    switch (type) {
    case MD_SPAN_EM: l->style |= MARKDOWN_EM; break;
    case MD_SPAN_STRONG: l->style |= MARKDOWN_STRONG; break;
    case MD_SPAN_A: l->style |= MARKDOWN_LINK; break;
    case MD_SPAN_IMG: l->style |= MARKDOWN_DIM; break;
    case MD_SPAN_DEL: l->style |= MARKDOWN_STRIKE; break;
    case MD_SPAN_CODE: l->style |= MARKDOWN_CODE; break;
    default: break;
    }
    return 0;
}

static int leave_span(MD_SPANTYPE type, void *detail, void *context) {
    (void)type;
    (void)detail;
    Layout *l = context;
    l->style = ((unsigned *)l->spans.items)[--l->spans.count];
    return 0;
}

static int entity(const char *text, MD_SIZE size) {
    if (size >= 4 && text[1] == '#') {
        unsigned at = 2, base = 10, value = 0;
        if (text[at] == 'x' || text[at] == 'X') { ++at; base = 16; }
        for (; at < size - 1; ++at) {
            unsigned digit = text[at] >= 'a' ? (unsigned)(text[at] - 'a' + 10) :
                             text[at] >= 'A' ? (unsigned)(text[at] - 'A' + 10) : (unsigned)(text[at] - '0');
            if (digit >= base || value > (0x10FFFFu - digit) / base) return REPLACEMENT_CHAR;
            value = value * base + digit;
        }
        if (value == '\n' || value == '\r' || value == '\t') return ' ';
        return value < 32 || (value >= 127 && value <= 159) ||
               (value >= 0xD800 && value <= 0xDFFF) ? REPLACEMENT_CHAR : (int)value;
    }
    static const struct { const char *name; int cp; } names[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'},
        {"&apos;", '\''}, {"&nbsp;", ' '}, {"&ndash;", 0x2013}, {"&mdash;", 0x2014}, {"&hellip;", 0x2026},
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        if (strlen(names[i].name) == size && memcmp(text, names[i].name, size) == 0) return names[i].cp;
    }
    return 0; // Keep other named entities visible as source text.
}

static int parse_text(MD_TEXTTYPE type, const char *text, MD_SIZE size, void *context) {
    Layout *l = context;
    if (type == MD_TEXT_SOFTBR || (type == MD_TEXT_BR && l->in_cell)) return !cell(l, ' ');
    if (type == MD_TEXT_BR) return !flush(l, true);
    if (type == MD_TEXT_NULLCHAR) return !cell(l, REPLACEMENT_CHAR);
    if (type == MD_TEXT_ENTITY) {
        int cp = entity(text, size);
        if (cp) return !cell(l, cp);
    }
    for (MD_SIZE at = 0; at < size;) {
        if (text[at] == '\n' && !l->in_cell) {
            if (!flush(l, true)) return 1;
            ++at;
        } else if (text[at] == '\t') {
            int pad = l->code ? TAB_COLUMNS - (int)(l->text.count % TAB_COLUMNS) : 1;
            while (pad--) if (!cell(l, ' ')) return 1;
            ++at;
        } else {
            char tail[5] = {0};
            const char *start = text + at;
            if (size - at < 4) {
                memcpy(tail, start, size - at);
                start = tail;
            }
            int bytes;
            int cp = GetCodepointNext(start, &bytes);
            at += (MD_SIZE)bytes;
            if (cp >= 32 && !cell(l, cp)) return 1;
        }
    }
    return 0;
}

int chat_markdown_layout(Aids_String_Slice text, int columns, Aids_Array *glyphs) {
    if (!text.len) return 0;
    if (text.len > UINT_MAX || columns < 1) return -1;
    Layout l = {.out = glyphs, .columns = columns, .prefix = -1,
                .text.item_size = sizeof(Cell), .lists.item_size = sizeof(List),
                .spans.item_size = sizeof(unsigned), .table.item_size = sizeof(Table_Cell)};
    static const MD_PARSER parser = {
        .flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML,
        .enter_block = enter_block, .leave_block = leave_block,
        .enter_span = enter_span, .leave_span = leave_span, .text = parse_text,
    };
    size_t start = glyphs->count;
    int result = md_parse((const char *)text.str, (MD_SIZE)text.len, &parser, &l);
    aids_array_free(&l.text);
    aids_array_free(&l.lists);
    aids_array_free(&l.spans);
    aids_array_free(&l.table);
    if (result) {
        glyphs->count = start;
        return -1;
    }
    return l.row ? l.row : 1;
}

static bool frontmatter_field(Aids_String_Slice line) {
    if (line.str[0] == ' ' || line.str[0] == '\t') return false;
    for (size_t i = 1; i < line.len; ++i) {
        if (line.str[i] == ':' &&
            (i + 1 == line.len || line.str[i + 1] == ' ' || line.str[i + 1] == '\t')) return true;
    }
    return false;
}

static Aids_String_Slice frontmatter(Aids_String_Slice *body) {
    const Aids_String_Slice fence = aids_string_slice_from_cstr(YAML_FENCE);
    const Aids_String_Slice end = aids_string_slice_from_cstr(YAML_END);
    Aids_String_Slice rest = *body, line;
    if (!aids_string_slice_tokenize(&rest, '\n', &line)) return (Aids_String_Slice){0};
    aids_string_slice_trim_right(&line);
    if (aids_string_slice_compare(&line, &fence)) return (Aids_String_Slice){0};
    const unsigned char *start = rest.str;
    bool field = false;
    while (aids_string_slice_tokenize(&rest, '\n', &line)) {
        aids_string_slice_trim_right(&line);
        if (!aids_string_slice_compare(&line, &fence) || !aids_string_slice_compare(&line, &end)) {
            if (!field) break;
            *body = rest;
            return aids_string_slice_from_parts(start, (unsigned long)(line.str - start));
        }
        // A leading thematic break is ordinary Markdown unless a mapping follows it.
        if (!field && line.len && line.str[0] != '#') {
            if (!frontmatter_field(line)) break;
            field = true;
        }
    }
    return (Aids_String_Slice){0};
}

int chat_markdown_file_layout(Aids_String_Slice text, int columns, Aids_Array *glyphs) {
    Aids_String_Slice bom = aids_string_slice_from_cstr(UTF8_BOM);
    if (aids_string_slice_starts_with(&text, bom)) aids_string_slice_skip(&text, bom.len);
    Aids_String_Slice metadata = frontmatter(&text);
    size_t start = glyphs->count;
    int rows = chat_markdown_layout(text, columns, glyphs);
    if (rows < 0 || !metadata.len) return rows;
    if (columns < 1 || metadata.len > UINT_MAX) return -1;

    // Keep literal YAML accessible after the rendered body, including in compact previews.
    static const char title[] = "Frontmatter";
    Layout l = {.out = glyphs, .columns = columns, .row = rows, .prefix = -1, .gap = true,
                .style = MARKDOWN_DIM | MARKDOWN_STRONG, .text.item_size = sizeof(Cell)};
    bool ok = !parse_text(MD_TEXT_NORMAL, title, sizeof title - 1, &l) && flush(&l, false);
    l.style = 0;
    l.code = true;
    ok = ok && !parse_text(MD_TEXT_CODE, (const char *)metadata.str, (MD_SIZE)metadata.len, &l) && flush(&l, false);
    aids_array_free(&l.text);
    if (ok) return l.row;
    glyphs->count = start;
    return -1;
}

bool chat_markdown_selection(const Markdown_Glyph *glyphs, size_t count, Aids_String_Builder *text) {
    const Markdown_Glyph *previous = NULL;
    for (size_t i = 0; i < count; ++i) {
        const Markdown_Glyph *glyph = &glyphs[i];
        if (!glyph->codepoint || glyph->style & MARKDOWN_DECORATION) continue;
        if (previous) {
            int rows = glyph->row - previous->row;
            if (rows == 1 && previous->style & MARKDOWN_WRAP) {
                if ((previous->style & MARKDOWN_WRAP_SPACE) && aids_string_builder_appendc(text, ' ') != AIDS_OK)
                    return false;
            } else if (rows) {
                for (int j = 0; j < rows; ++j)
                    if (aids_string_builder_appendc(text, '\n') != AIDS_OK) return false;
            } else {
                for (int col = previous->column + 1; col < glyph->column; ++col)
                    if (aids_string_builder_appendc(text, ' ') != AIDS_OK) return false;
            }
        }
        int bytes;
        const char *utf8 = CodepointToUTF8(glyph->codepoint, &bytes);
        if (aids_string_builder_append_slice(text, aids_string_slice_from_parts(
                (const unsigned char *)utf8, (size_t)bytes)) != AIDS_OK) return false;
        previous = glyph;
    }
    return true;
}
