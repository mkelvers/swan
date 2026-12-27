; What is in <script>, <style> and { } stays plain, as Swan reads one language in a file.

[(tag_name) (erroneous_end_tag_name)] @type
(attribute_name) @keyword
[(attribute_value) (quoted_attribute_value)] @string
(expression) @text
(entity) @constant
(comment) @comment

["if" "else if" "else" "then" "each" "as" "key" "await" "catch" "html" "const" "debug" "snippet" "render"] @keyword

["<" ">" "</" "/>" "=" "{" "}" "#" ":" "/" "@"] @punctuation
