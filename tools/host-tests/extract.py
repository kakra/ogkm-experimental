"""Cut definitions out of C source files at their syntactic boundaries.

The host tests compile pieces of the driver that cannot be compiled whole on
a host, such as functions of the kernel interface layer, which include Linux
headers. A piece is named by what it defines (a function, a macro, a variable
or a type), not by
the text around it, so a change elsewhere in the file does not move it.

Comments, string and character literals and preprocessor lines are masked
before braces and parentheses are counted, so a brace inside a comment or a
macro does not count. Every piece is emitted with a #line marker pointing to
its place in the source, so compiler messages and sanitizer reports name the
driver file and line.
"""

import re


class ExtractError(Exception):
    pass


def mask(text):
    """Return text with comments, literals and preprocessor lines blanked.

    Newlines are kept and every other masked character becomes a space, so
    offsets and line numbers stay the same.
    """
    out = list(text)
    i, n = 0, len(text)
    line_start = True

    def blank(a, b):
        for k in range(a, b):
            if out[k] != "\n":
                out[k] = " "

    while i < n:
        c = text[i]
        if line_start:
            j = i
            while j < n and text[j] in " \t":
                j += 1
            if j < n and text[j] == "#":
                # Preprocessor line with its continuations; comments inside
                # are blanked with it.
                k = j
                while k < n:
                    if text[k] == "\n" and text[k - 1] != "\\":
                        break
                    k += 1
                blank(i, k)
                i = k
                continue
            line_start = False
        if c == "\n":
            line_start = True
            i += 1
        elif text.startswith("/*", i):
            k = text.find("*/", i + 2)
            if k < 0:
                raise ExtractError("unterminated comment")
            blank(i, k + 2)
            i = k + 2
        elif text.startswith("//", i):
            k = text.find("\n", i)
            k = n if k < 0 else k
            blank(i, k)
            i = k
        elif c in "\"'":
            k = i + 1
            while k < n and text[k] != c:
                k += 2 if text[k] == "\\" else 1
            blank(i, k + 1)
            i = k + 1
        else:
            i += 1
    return "".join(out)


def _depths(masked):
    """Brace depth before each character."""
    depth = 0
    result = [0] * (len(masked) + 1)
    for i, c in enumerate(masked):
        result[i] = depth
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth < 0:
                raise ExtractError("unbalanced braces")
    result[len(masked)] = depth
    return result


def _match(masked, i, open_c, close_c):
    depth = 0
    for k in range(i, len(masked)):
        if masked[k] == open_c:
            depth += 1
        elif masked[k] == close_c:
            depth -= 1
            if depth == 0:
                return k
    raise ExtractError("no matching %r" % close_c)


def _line_of(text, offset):
    return text.count("\n", 0, offset) + 1


class Source:
    """One C file, with the masked text computed once."""

    def __init__(self, path, text=None):
        self.path = str(path)
        if text is None:
            with open(path, encoding="utf-8", errors="surrogateescape") as f:
                text = f.read()
        self.text = text
        self.masked = mask(text)
        self.depth = _depths(self.masked)

    def function(self, name, first=False):
        """The definition of function name, with its return type and
        storage class, as (start offset, end offset). With first, the first
        of several definitions, such as the real one before the stub in the
        #else branch of a feature test."""
        found = []
        for m in re.finditer(r"\b%s\s*\(" % re.escape(name), self.masked):
            if self.depth[m.start()] != 0:
                continue
            close = _match(self.masked, m.end() - 1, "(", ")")
            k = close + 1
            while k < len(self.masked) and self.masked[k].isspace():
                k += 1
            if k >= len(self.masked) or self.masked[k] != "{":
                continue  # a prototype or a call at file scope
            end = _match(self.masked, k, "{", "}")
            found.append((self._decl_start(m.start()), end + 1))
        if not found:
            raise ExtractError("%s: no definition of %s" % (self.path, name))
        if len(found) > 1 and not first:
            raise ExtractError("%s: %d definitions of %s" % (self.path, len(found), name))
        return found[0]

    def _decl_start(self, pos):
        """Walk back from the function name over the lines of its
        declaration specifiers, up to the end of what precedes it."""
        start = self.masked.rfind("\n", 0, pos) + 1
        while start > 0:
            prev_end = start - 1
            prev_start = self.masked.rfind("\n", 0, prev_end) + 1
            line = self.masked[prev_start:prev_end].strip()
            if not line or line.endswith((";", "}", "{")):
                break
            start = prev_start
        return start

    def macro(self, name):
        """A #define of name with its continuation lines."""
        m = None
        for m in re.finditer(r"^[ \t]*#[ \t]*define[ \t]+%s\b" % re.escape(name),
                             self.text, re.M):
            break
        else:
            raise ExtractError("%s: no #define %s" % (self.path, name))
        end = m.start()
        while True:
            nl = self.text.find("\n", end)
            if nl < 0:
                nl = len(self.text)
                break
            if self.text[nl - 1] != "\\":
                break
            end = nl + 1
        return m.start(), nl

    def decl(self, name):
        """The first file-scope declaration that names name: a variable, a
        typedef, or a declaring macro call such as DEFINE_SPINLOCK(name).
        Later statements that name it, such as module_param(), are left."""
        for m in re.finditer(r"\b%s\b" % re.escape(name), self.masked):
            if self.depth[m.start()] != 0:
                continue
            end = m.end()
            while end < len(self.masked) and self.masked[end] != ";":
                if self.masked[end] == "{":
                    end = _match(self.masked, end, "{", "}")
                elif self.masked[end] == "}":
                    raise ExtractError("%s: %s is not in a declaration" % (self.path, name))
                end += 1
            return self._stmt_start(m.start()), end + 1
        raise ExtractError("%s: no declaration of %s" % (self.path, name))

    def _stmt_start(self, pos):
        """Walk back from pos to the start of its statement: past the end
        of the previous statement or function body, over braces that belong
        to the statement itself (a struct body)."""
        k = pos - 1
        while k >= 0:
            c = self.masked[k]
            if c == ";":
                break
            if c == "}":
                open_k = self._match_back(k)
                j = open_k - 1
                while j >= 0 and self.masked[j].isspace():
                    j -= 1
                if j < 0 or self.masked[j] == ")":
                    break  # a function body ends here
                k = open_k
            k -= 1
        k += 1
        while k < pos and self.masked[k].isspace():
            k += 1
        line_start = self.masked.rfind("\n", 0, k) + 1
        return line_start if not self.masked[line_start:k].strip() else k

    def _match_back(self, close):
        depth = 0
        for k in range(close, -1, -1):
            if self.masked[k] == "}":
                depth += 1
            elif self.masked[k] == "{":
                depth -= 1
                if depth == 0:
                    return k
        raise ExtractError("no matching '{'")

    def piece(self, kind, name):
        if kind == "macro":
            start, end = self.macro(name)
        elif kind == "decl":
            start, end = self.decl(name)
        elif kind == "first":
            start, end = self.function(name, first=True)
        else:
            start, end = self.function(name)
        return '#line %d "%s"\n%s\n' % (_line_of(self.text, start), self.path,
                                        self.text[start:end])


def extract(path, names, text=None):
    """Concatenate the named pieces of one file, in the order given.

    A name is a function name, macro:NAME for a #define, decl:NAME for the
    file-scope declaration of a variable or type, or first:NAME for the first
    of several definitions of a function, or opt:NAME for a function that
    only some trees have: it is cut out with a #define HOST_HAVE_NAME before
    it, and left out where the tree has none.
    """
    src = Source(path, text)
    parts = []
    for name in names:
        kind, _, ident = name.rpartition(":")
        if kind == "opt":
            try:
                piece = src.piece("function", ident)
            except ExtractError:
                continue
            parts.append("#define HOST_HAVE_%s 1\n%s" % (ident, piece))
            continue
        parts.append(src.piece(kind or "function", ident))
    return "".join(parts)
