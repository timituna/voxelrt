# 0030: Project folder format and safe saving

**Decision.** A project is a folder: JSON for the project, the materials and the scene, and one binary file per
model, named by its `Uuid`. Everything is written under temporary names first and renamed only when all of it
was written, `project.vxproj` last.

**Why.** JSON can be read, compared and repaired; models are too large for it. Names by `Uuid` mean that renaming
never moves files. A full disk or a crash while writing leaves the previous save as it was.

**Consequences**

- Only models that changed are written. A crash in the short moment of renaming can mix two saves; the
  automatic copy covers that.
- Every file has a version. Newer ones are refused; older ones are upgraded in one place while loading. One
  small project per version stays in `tests/projects` and is opened by a test.
- Loading trusts nothing. A missing or damaged model becomes a placeholder that keeps its references and its
  file, and so does a missing material that voxels have. Both are listed for the user.
- A project that was damaged when it was opened never loses files by saving: see
  [damaged projects](../v2.5-notes.md#damaged-projects).
- The model files use the encoder that undo uses ([layout](../v2-notes.md#model-files)).
- The automatic copy in `.recovery/` is a complete project written by the same code.
