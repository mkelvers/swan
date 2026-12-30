(xml_declaration) @keyword
(doctype) @keyword
(comment) @comment
(entity_reference) @string

(start_tag (name) @type)
(end_tag (name) @type)
(self_closing_tag (name) @type)

(attribute name: (_) @keyword)
(attribute value: (_) @string)
(number) @number

[
  "<?" "?>" "<" ">" "</" "/>" "=" "<!--" "-->" "<!DOCTYPE"
] @punctuation
