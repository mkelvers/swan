"""Small projects in which Swan was wrong once. They only bring the text: the same checks as everywhere find the mistake."""

import os


def write(folder, name, data):
    path = os.path.join(folder, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)

    with open(path, "wb") as file:
        file.write(data if isinstance(data, bytes) else data.encode())


def embedded_code(folder):
    script = "".join("function name%d(a, b) {\n    return a + b * %d;\n}\n" % (i, i) for i in range(120))
    write(folder, "page.html", "<!doctype html>\n<title>Page</title>\n<script>\n%s</script>\n<p>Text</p>\n" % script)


CASES = {
    # What it is about: the project, the languages and the checks that could see it. Then how the reason starts if a check rightly can't say anything.
    "typing in a long script inside a page": (embedded_code, "html,javascript,css", "editing,colours"),
}
