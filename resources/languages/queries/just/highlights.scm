[
  "export" "import" "alias" "set" "shell" "if" "else"
] @keyword

(recipe_header name: (identifier) @function)
(dependency name: (identifier) @function)
(dependency_expression name: (identifier) @function)
(function_call name: (identifier) @function)
(assignment left: (identifier) @variable)
(parameter name: (identifier) @variable)
(boolean) @constant
[(string) (external_command)] @string
(comment) @comment
(shebang) @keyword
