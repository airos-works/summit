package works.airos.summit.browser

/** A document provider supplies display names and opaque IDs, not local paths.
 * Keep just the approved names and IDs for the copy after confirmation. */
internal class UploadTree(val name: String, root: String) {
  val files = mutableListOf<Pair<String, String>>()
  private val directories = ArrayDeque<Pair<String, String>>()
  private val visited = mutableSetOf(root)
  private val paths = mutableSetOf<String>()

  init {
    require(valid(name))
    directories.add("" to root)
  }

  private fun valid(part: String) =
    part.isNotBlank() && part != "." && part != ".." && part.none { it == '/' || it == '\\' || it.isISOControl() }

  fun nextDirectory() = directories.removeFirstOrNull()

  fun add(parent: String, part: String, id: String, directory: Boolean) {
    require(valid(part))
    if (part.startsWith('.')) return
    val path = if (parent.isEmpty()) part else "$parent/$part"
    require(path.length <= 4096 && paths.add(path))
    if (directory) {
      if (visited.add(id)) {
        require(visited.size <= 50000)
        directories.add(path to id)
      }
    } else {
      require(files.size < 50000)
      files.add(path to id)
    }
  }
}
