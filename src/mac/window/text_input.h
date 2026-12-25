#pragma once

#import "view.h"

// What input methods ask for, such as those for accents and Japanese.
@interface EditorView (TextInput) <NSTextInputClient>
@end
