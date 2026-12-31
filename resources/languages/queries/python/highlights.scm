(call function: (identifier) @function)
(call function: (attribute attribute: (identifier) @function))

; Path(x) looks like a call, so these come after @function.
(identifier) @type_if_capitalized
(identifier) @constant_if_uppercase

(function_definition name: (identifier) @function)
(decorator (identifier) @function)
(decorator (attribute attribute: (identifier) @function))
(decorator (call function: (identifier) @function))
(decorator (call function: (attribute attribute: (identifier) @function)))
(class_definition name: (identifier) @type)
(type (identifier) @type)
(type (generic_type (identifier) @type))
(type (attribute attribute: (identifier) @type))

[
  "and" "as" "assert" "async" "await" "break" "case" "class" "continue" "def" "del" "elif" "else" "except" "exec"
  "finally" "for" "from" "global" "if" "import" "in" "is" "lambda" "match" "nonlocal" "not" "or" "pass" "print" "raise"
  "return" "try" "type" "while" "with" "yield" "is not" "not in"
  "@"
] @keyword

((identifier) @keyword (#any-of? @keyword "self" "cls"))

["(" ")" "[" "]" "{" "}" "," ";" ":" "."] @punctuation

[(integer) (float)] @number
[(true) (false) (none) (ellipsis)] @constant
(string) @string

; Inside {} is code again.
(interpolation) @text
(interpolation ["{" "}"] @punctuation)

(comment) @comment
