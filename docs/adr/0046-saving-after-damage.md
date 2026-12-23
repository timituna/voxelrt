# 0046: Saving goes by what was loaded, and never loses what could not be read

**Decision.** A session remembers which files of the project it has loaded or written, and which of them said more than it
could use. Saving deletes only files of the first kind, and only if there were none of the second kind and none missing
when the project was opened. Before it replaces one of the second kind, it keeps that file with `.damaged` added to its
name.

**Why.** Before, saving looked into the folder and took everything that the scene did not need for unused. That is wrong as
soon as a file is damaged, or a line is lost in a merge: what nobody mentions any more was deleted, and what was loaded
as something else was saved like that. Each case had been corrected separately (0.4.1), and others were found.

**Consequences**

- A reader has one way to leave something out: a warning for the user, which also marks the file. So a new kind of damage
  cannot forget to keep the file.
- What is missing gets a placeholder where that is possible: a group that cannot be opened, or a material *Missing
  material 5* for voxels that have the number 5. The references stay, and everything is back when the file is.
- Groups that `project.vxproj` does not list are found in the folder, and become blueprints with a warning. To get rid of
  one, delete it in the Blueprints panel. Unless something else is damaged, saving deletes its files then, because this
  session loaded them.
- Files that the program does not know stay where they are.
- A project that was damaged can contain files that nothing needs. They are deleted by hand.
