# V.Dream contribution guidelines

## Code guidelines
The code must be clean and free of comments, docstrings, or anything else that doesn't add any real value; they are only allowed in specific cases and if they are truly relevant. A good example is when you need to indicate what something is that is represented only by a memory address. The best way to determine whether a comment is necessary is to ask yourself if the comment explains the “what” (what the code does)—in which case NO comment is needed—or if it explains the “why” (why it’s there or what it represents, if that cannot be determined by looking at the code). All comments must be strictly in English and as short and descriptive as possible, just as the names of variables, functions, methods, classes, structs, and any data types should be in English, short, and descriptive and follow the language's own naming convention; for example, in C, it's snake_case. If there is any internal content that isn't in English and isn't visible to the user—such as a `lang.json` file for translating the GUI into other languages—it's not a coincidence or intentional; it's an error and needs to be translated.

All code must follow the Allman coding style, which breaks the line before the opening curly brace so that both { and } are perfectly vertically aligned with the declaration. In addition, the code must be indented using clean tabs. Here is an example:

```c
#include <stdio.h>

int	main(void)
{
	printf("Welcome to V.Dream!\n");
	return 0;
}
```

And the return values will only be enclosed in () if it is a complex or large operation, such as a ternary expression. For example:

```c
int	main(void)
{
	return (0); // no
	return 0 // yes

	return a * b + (c >> 2) - 1; // no
	return (a * b + (c >> 2) - 1); // yes
}
```

Additionally, control structures (if, while, for...) are forbidden from using curly braces if their body consists of only a single line. However, that line must still be indented as usual.

## Dependencies guidelines
We will strive to use the minimum number of external dependencies whenever possible, especially if they are dependencies that are easy to replicate and implement without much difficulty. On the other hand, dependencies such as SDL and Qt are essential and will not be removed under any circumstances. 

## Pull request & commit guidelines
Both pull requests and commits should be clear and include a brief description of their purpose in the message, for example, “[BUGFIX] Fixed the segfault issue when loading a ROM into RAM.”

Do not attempt to submit a pull request until you have verified that it does not break anything and that the project will continue to compile normally, and after you have confirmed that the new code complies with all the guidelines mentioned in the other sections of this file.