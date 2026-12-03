export const importsRoot = "/imports"
export const importLimit = 32 * 1024 * 1024
export const importCapacity = 64 * 1024 * 1024
export const importCount = 256

export function fileDirectory(path = "/tmp", {
  readOnly = false, maxBytes = 64 * 1024, capacity = Infinity, maxFiles = 16,
} = {}) {
  const files = new Map()
  let used = 0
  return {
    asset(pathname) {
      return pathname.startsWith(path + "/") ? files.get(pathname.slice(path.length + 1))?.bytes ?? null : undefined
    },
    install(entries) {
      const length = entries.reduce((sum, [, bytes]) => sum + bytes.byteLength, 0)
      if (length + used > capacity || entries.length + files.size > maxFiles) return false
      for (const [name, bytes] of entries) files.set(name, { bytes: new Uint8Array(bytes) })
      used += length
      return true
    },
    configureWasi(wasi, memory) {
      return directoryWasi(wasi, memory, path, files, readOnly, maxBytes, maxFiles)
    },
  }
}

export function selectedFiles() {
  return fileDirectory(importsRoot, {
    readOnly: true, maxBytes: importLimit, capacity: importCapacity, maxFiles: importCount,
  })
}

function directoryWasi(wasi, memory, path, files, readOnly, maxBytes, maxFiles) {
  const directory = 3
  const descriptors = new Map()
  const scope = new TextEncoder().encode(path)
  const decoder = new TextDecoder()
  const badDescriptor = 8, alreadyExists = 20, invalid = 28, missing = 44, noSpace = 51, notCapable = 76
  // FD_READ, FD_SEEK, FD_TELL, PATH_OPEN, PATH_FILESTAT_GET, FD_FILESTAT_GET
  const rights = readOnly ? 0x242026n : 0x3fffffffn
  const mem = () => new Uint8Array(memory().buffer)
  const view = () => new DataView(memory().buffer)
  let nextDescriptor = 4

  function name(address, length) {
    const bytes = mem().subarray(address, address + length)
    const value = decoder.decode(bytes.buffer instanceof ArrayBuffer ? bytes : bytes.slice()).replace(/^\.\//, "")
    if (!value || value === "." || value === ".." || /[\/\0]/.test(value)) return null
    return value
  }

  function stat(ptr, dir, length) {
    mem().fill(0, ptr, ptr + 64)
    view().setUint8(ptr + 16, dir ? 3 : 4)
    view().setBigUint64(ptr + 24, 1n, true)
    view().setBigUint64(ptr + 32, BigInt(length), true)
    return 0
  }

  function seek(fd, offset, whence, out) {
    const entry = descriptors.get(fd)
    if (!entry) return wasi.fd_seek(fd, offset, whence, out)
    const start = [0, entry.offset, entry.file.bytes.length][whence]
    if (start === undefined) return invalid
    const position = BigInt(start) + offset
    if (position < 0 || position > maxBytes) return invalid
    entry.offset = Number(position)
    view().setBigUint64(out, position, true)
    return 0
  }

  return {
    ...wasi,
    fd_prestat_get(fd, out) {
      if (fd !== directory) return badDescriptor
      view().setUint32(out, 0, true)
      view().setUint32(out + 4, scope.length, true)
      return 0
    },
    fd_prestat_dir_name(fd, out, length) {
      if (fd !== directory) return badDescriptor
      if (length < scope.length) return invalid
      mem().set(scope, out)
      return 0
    },
    fd_fdstat_get(fd, out) {
      const entry = descriptors.get(fd)
      if (!entry && fd !== directory) return wasi.fd_fdstat_get(fd, out)
      mem().fill(0, out, out + 24)
      view().setUint8(out, entry ? 4 : 3)
      view().setUint16(out + 2, entry?.append ? 1 : 0, true)
      view().setBigUint64(out + 8, entry?.rights ?? rights, true)
      view().setBigUint64(out + 16, entry ? 0n : rights, true)
      return 0
    },
    fd_fdstat_set_flags(fd, flags) {
      const entry = descriptors.get(fd)
      if (!entry) return wasi.fd_fdstat_set_flags(fd, flags)
      if (flags & ~1) return invalid
      entry.append = !!(flags & 1)
      return 0
    },
    fd_filestat_get(fd, out) {
      const entry = descriptors.get(fd)
      if (entry || fd === directory) return stat(out, !entry, entry?.file.bytes.length ?? 0)
      return wasi.fd_filestat_get(fd, out)
    },
    path_filestat_get(fd, _flags, address, length, out) {
      if (fd !== directory) return badDescriptor
      const key = name(address, length)
      if (key === null) return notCapable
      const file = files.get(key)
      return file ? stat(out, false, file.bytes.length) : missing
    },
    path_open(fd, _flags, address, length, flags, rights, _inherited, fdflags, out) {
      if (fd !== directory) return badDescriptor
      const key = name(address, length)
      if (key === null) return notCapable
      if (readOnly && ((flags & 13) || (rights & 64n))) return notCapable
      if (flags & 2) return invalid
      let file = files.get(key)
      if (file && (flags & 4)) return alreadyExists
      if (!file && !(flags & 1)) return missing
      if (descriptors.size >= 16) return noSpace
      if (!file) {
        if (files.size >= maxFiles) return noSpace
        file = { bytes: new Uint8Array() }
        files.set(key, file)
      }
      if (flags & 8) file.bytes = new Uint8Array()
      const handle = nextDescriptor++
      descriptors.set(handle, { file, offset: 0, rights, append: !!(fdflags & 1) })
      view().setUint32(out, handle, true)
      return 0
    },
    path_unlink_file(fd, address, length) {
      if (fd !== directory) return badDescriptor
      if (readOnly) return notCapable
      const key = name(address, length)
      if (key === null) return notCapable
      return files.delete(key) ? 0 : missing
    },
    fd_close(fd) { return descriptors.delete(fd) ? 0 : wasi.fd_close(fd) },
    fd_seek: seek,
    fd_tell(fd, out) { return seek(fd, 0n, 1, out) },
    fd_read(fd, vectors, count, out) {
      const entry = descriptors.get(fd)
      if (!entry) return wasi.fd_read(fd, vectors, count, out)
      if (!(entry.rights & 2n)) return notCapable
      let bytes = 0
      for (let i = 0; i < count; i++) {
        const address = view().getUint32(vectors + 8 * i, true)
        const length = view().getUint32(vectors + 8 * i + 4, true)
        const read = entry.file.bytes.subarray(entry.offset, entry.offset + length)
        mem().set(read, address)
        entry.offset += read.length
        bytes += read.length
        if (read.length < length) break
      }
      view().setUint32(out, bytes, true)
      return 0
    },
    fd_write(fd, vectors, count, out) {
      const entry = descriptors.get(fd)
      if (!entry) return wasi.fd_write(fd, vectors, count, out)
      if (!(entry.rights & 64n)) return notCapable
      if (entry.append) entry.offset = entry.file.bytes.length
      let bytes = 0
      for (let i = 0; i < count; i++) bytes += view().getUint32(vectors + 8 * i + 4, true)
      const end = entry.offset + bytes
      if (end > maxBytes) return noSpace
      if (end > entry.file.bytes.length) {
        const grown = new Uint8Array(end)
        grown.set(entry.file.bytes)
        entry.file.bytes = grown
      }
      for (let i = 0; i < count; i++) {
        const address = view().getUint32(vectors + 8 * i, true)
        const length = view().getUint32(vectors + 8 * i + 4, true)
        entry.file.bytes.set(mem().subarray(address, address + length), entry.offset)
        entry.offset += length
      }
      view().setUint32(out, bytes, true)
      return 0
    },
  }
}
