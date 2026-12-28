// The part of the script host that runs in JavaScript. C++ (src/scripting/engine.cpp) evaluates this file for each config
// and then calls the function `receive`. The two sides exchange only texts and numbers:
//
//   receive(event, id, ...)     "file"        name, imports as JSON, function. The first file is the config.
//                               "load"        runs the config
//                               "transform"   transformation, text, context as JSON
//                               "command"     phrase, context as JSON
//                               "reply"       the result of "timer", "exec", or "fetch"
//                               "failed"      an error of JavaScriptCore, for example in the syntax of a file
//   native(request, id, text)   "result" and "error" answer a call. "timer", "exec", and "fetch" start work, and a "reply"
//                               follows. "stop" ends that work. "print" writes a line.
(native) => {
  "use strict"
  const isRecord = (value) => value !== null && typeof value === "object" && !Array.isArray(value)
  const isText = (value) => typeof value === "string" && value.trim() !== ""
  const need = (condition, message) => { if (!condition) throw new Error(message) }

  // The position comes from JavaScriptCore. The first line of each file is a line from the host.
  function describe(error) {
    if (!isRecord(error) && !(error instanceof Error)) return `Error: ${String(error)}`
    const place = isText(error.sourceURL) ? `${error.sourceURL}:${error.line - 1}:${error.column ?? 1}: ` : ""
    return `${error.name ?? "Error"}: ${place}${error.message ?? String(error)}`
  }

  // --- Work outside of the script ---------------------------------------------------------------------------

  const waiting = new Map() // id → function that gets the reply
  let lastId = 0
  function request(kind, text, done) {
    const id = ++lastId
    native(kind, id, text) // Throws if the user did not approve this script.
    waiting.set(id, done)
    return id
  }
  function stop(id) {
    if (waiting.delete(id)) native("stop", id, "")
  }

  let timers = 0
  globalThis.setTimeout = (callback, delay, ...values) => {
    if (typeof callback !== "function") throw new TypeError("setTimeout callback must be a function")
    need(timers < 64, "Too many active timers (max 64)")
    const id = request("timer", String(Math.min(60000, Math.max(0, Number(delay) || 0))), () => { --timers; callback(...values) })
    ++timers
    return id
  }
  globalThis.clearTimeout = (id) => {
    if (waiting.has(id)) --timers
    stop(id)
  }
  globalThis.queueMicrotask = (callback) => { Promise.resolve().then(callback) }
  const print = (prefix) => (...values) => native("print", 0, prefix + values.map(String).join(" "))
  globalThis.console = Object.freeze({ log: print(""), info: print(""), debug: print(""), warn: print("warn: "), error: print("error: ") })

  // --- AbortController --------------------------------------------------------------------------------------

  const named = (name, message) => Object.assign(new Error(message), { name })
  let newSignal, abort
  globalThis.AbortSignal = class AbortSignal {
    static #key = {}
    static {
      newSignal = () => new AbortSignal(this.#key)
      abort = (signal, reason = named("AbortError", "This operation was aborted")) => {
        if (signal.#aborted) return
        signal.#aborted = true
        signal.#reason = reason
        const event = Object.freeze({ type: "abort", target: signal })
        for (const listener of [signal.#onabort, ...signal.#listeners]) {
          try {
            if (typeof listener === "function") listener.call(signal, event)
            else listener?.handleEvent?.(event)
          } catch (error) {
            console.error(describe(error))
          }
        }
        signal.#listeners.clear()
      }
    }
    #aborted = false
    #reason
    #onabort = null
    #listeners = new Set()
    constructor(key) { if (key !== AbortSignal.#key) throw new TypeError("Illegal constructor") }
    get aborted() { return this.#aborted }
    get reason() { return this.#reason }
    get onabort() { return this.#onabort }
    set onabort(listener) { this.#onabort = typeof listener === "function" ? listener : null }
    addEventListener(type, listener) { if (type === "abort" && !this.#aborted) this.#listeners.add(listener) }
    removeEventListener(type, listener) { if (type === "abort") this.#listeners.delete(listener) }
    throwIfAborted() { if (this.#aborted) throw this.#reason }
    static abort(reason) {
      const signal = newSignal()
      abort(signal, reason)
      return signal
    }
    static timeout(delay) {
      if (!(Number(delay) >= 0)) throw new TypeError("AbortSignal.timeout requires a non-negative finite number")
      const signal = newSignal()
      setTimeout(() => abort(signal, named("TimeoutError", "The operation was aborted due to timeout")), delay)
      return signal
    }
  }
  globalThis.AbortController = class AbortController {
    #signal = newSignal()
    get signal() { return this.#signal }
    abort(reason) { abort(this.#signal, reason) }
  }

  // --- fetch and child_process ------------------------------------------------------------------------------

  globalThis.fetch = (input, options = {}) => new Promise((resolve, reject) => {
    const { method = "GET", headers = {}, body, signal = input?.signal } = options
    if (signal != null && !(signal instanceof AbortSignal)) throw new TypeError("fetch signal must be an AbortSignal")
    signal?.throwIfAborted()
    if (body != null && /^(GET|HEAD)$/i.test(method)) throw new TypeError("Request with GET/HEAD method cannot have body")
    const text = JSON.stringify({
      url: String(input?.url ?? input),
      method: method.toUpperCase(),
      headers: Object.entries(Array.isArray(headers) ? Object.fromEntries(headers) : headers).map((pair) => pair.map(String)),
      body: body == null ? null : String(body),
    })
    const onAbort = () => { stop(id); reject(signal.reason) }
    const id = request("fetch", text, (reply) => {
      signal?.removeEventListener("abort", onAbort)
      const { error, status, statusText, url, headers, body } = JSON.parse(reply)
      if (error) return reject(new TypeError(error))
      const fields = new Map(headers.map(([name, value]) => [name.toLowerCase(), value]))
      let bodyUsed = false
      const text = async () => { bodyUsed = true; return body }
      resolve(Object.freeze({
        ok: status >= 200 && status < 300, status, statusText, url, text,
        json: async () => JSON.parse(await text()),
        get bodyUsed() { return bodyUsed },
        headers: Object.freeze({ get: (name) => fields.get(String(name).toLowerCase()) ?? null, has: (name) => fields.has(String(name).toLowerCase()) }),
      }))
    })
    signal?.addEventListener("abort", onAbort)
  })

  // `file` is null for a shell command.
  function run(file, args, { cwd = "", input = "", timeout = 10000, maxBuffer = 1048576, env = {} } = {}, callback) {
    const limit = (value, low, high) => Math.min(high, Math.max(low, Math.floor(Number(value) || low)))
    const text = JSON.stringify({
      arguments: file === null ? ["/bin/sh", "-c", ...args] : [file.startsWith("/") ? null : "/usr/bin/env", file, ...args].filter((item) => item !== null).map(String),
      cwd: String(cwd), input: String(input), timeout: limit(timeout, 1, 60000), maxBuffer: limit(maxBuffer, 1024, 16777216),
      env: Object.entries(env).map((pair) => pair.map(String)),
    })
    const child = { killed: false, kill() { child.killed = true; stop(id); return true } }
    const id = request("exec", text, (reply) => {
      const { error, code, killed, stdout, stderr } = JSON.parse(reply)
      child.killed = killed
      callback(error ? Object.assign(new Error(error), { code, killed, stdout, stderr }) : null, stdout, stderr)
    })
    return child
  }
  const custom = Symbol.for("nodejs.util.promisify.custom")
  // The last argument that is a function gets the result, as in Node.
  function withPromise(start) {
    const split = (values) => [values.filter((value) => typeof value !== "function"), values.find((value) => typeof value === "function")]
    const call = (...values) => {
      const [options, callback = (error) => { if (error) console.error(describe(error)) }] = split(values)
      try { return start(options, callback) } catch (error) { callback(error, "", ""); return { killed: false, kill: () => false } }
    }
    call[custom] = (...values) => new Promise((resolve, reject) => {
      start(values, (error, stdout, stderr) => { if (error) reject(error); else resolve({ stdout, stderr }) })
    })
    return Object.freeze(call)
  }
  const execFile = withPromise(([file, ...rest], done) => run(String(file), Array.isArray(rest[0]) ? rest[0] : [], rest.find(isRecord), done))
  const exec = withPromise(([command, options], done) => run(null, [String(command)], options, done))
  function promisify(original) {
    if (typeof original !== "function") throw new TypeError("promisify expects a function")
    return original[custom] ?? function (...values) {
      return new Promise((resolve, reject) => original.call(this, ...values, (error, value) => { if (error) reject(error); else resolve(value) }))
    }
  }
  promisify.custom = custom

  // --- Actions and captures ---------------------------------------------------------------------------------

  const actions = {
    openUrl: (url) => ({ type: "openUrl", url }),
    openApplication: (application) => ({ type: "openApplication", application }),
    openPath: (path) => ({ type: "openPath", path }),
    typeText: (text) => ({ type: "typeText", text }),
    press: (input) => typeof input === "string" ? { type: "press", key: input } : { type: "press", key: input.key, modifiers: input.modifiers, repeat: input.repeat },
  }
  // Returns the form that C++ reads: { type, value, modifiers, repeat }.
  function checked(action) {
    need(isRecord(action), "Invalid NativeAction")
    const { type, url, application, path, text, key, modifiers = [], repeat = 1 } = action
    switch (type) {
      case "openUrl":
        need(typeof url === "string" && /^[a-z][a-z0-9+.-]*:/i.test(url), "openUrl requires an absolute URL")
        need(!/^(javascript|data|file):/i.test(url), "openUrl rejects javascript:, data:, and file: URLs")
        return { type, value: url }
      case "openApplication":
        need(isText(application), "openApplication requires a name")
        return { type, value: application }
      case "openPath":
        need(isText(path), "openPath requires a path")
        return { type, value: path }
      case "typeText":
        need(typeof text === "string", "typeText requires a string")
        return { type, value: text }
      case "press":
        need(typeof key === "string" && key !== "", "press requires a key")
        need(Array.isArray(modifiers), "press.modifiers must be an array")
        for (const name of modifiers) need(["command", "control", "option", "shift"].includes(name), `Invalid press modifier: ${name}`)
        need(Number.isInteger(repeat) && repeat >= 1 && repeat <= 100, "press.repeat must be 1..100")
        return { type, value: key, modifiers: [...modifiers], repeat }
    }
    throw new Error(`Unknown NativeAction type: ${type}`)
  }

  const captures = {
    digit: ({ min = 0, max = 9 } = {}) => ({ type: "digit", min, max }),
    letter: () => ({ type: "letter" }),
    text: () => ({ type: "text" }),
    choice: (values) => ({ type: "choice", choices: Array.isArray(values) ? Object.fromEntries(values.map((value) => [value, [value]])) : values }),
    union: (...members) => ({ type: "union", members: members.flatMap((member) => (member.type === "union" ? member.members : member)) }),
  }
  const kDigits = ["zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"]
  const kLetters = Object.fromEntries("alpha bravo charlie delta echo foxtrot golf hotel india juliet kilo lima mike november oscar papa quebec romeo sierra tango uniform victor whiskey xray yankee zulu alfa juliett x-ray"
    .split(" ").map((name) => [name, name[0]]))
  const words = (text) => String(text).trim().replace(/[.?!,;:]+$/, "").trim().toLowerCase().split(/\s+/).filter(Boolean)

  // Each function returns [value, count of the used words] for the words from `at`, or undefined.
  const matchers = {
    digit({ min, max }, spoken, at) {
      const word = spoken[at] === "oh" ? "zero" : spoken[at]
      const value = /^\d$/.test(word) ? Number(word) : kDigits.indexOf(word)
      return value >= Math.max(0, min) && value <= max ? [value, 1] : undefined
    },
    letter(_, spoken, at) {
      const value = /^[a-z]$/.test(spoken[at]) ? spoken[at] : kLetters[spoken[at]]
      return value && [value, 1]
    },
    choice({ choices }, spoken, at) {
      const found = Object.entries(choices).flatMap(([value, names]) => names.map((name) => [value, words(name)]))
        .filter(([, name]) => name.length > 0 && name.every((word, i) => spoken[at + i] === word))
      const best = found.sort((a, b) => b[1].length - a[1].length)[0]
      return best && [best[0], best[1].length]
    },
    union({ members }, spoken, at) {
      for (const member of members) {
        const found = matchers[member.type]?.(member, spoken, at)
        if (found) return found
      }
    },
  }
  // Compares the words with a phrase such as "open tab {n}". Returns the captures and the number of equal words.
  function match(phrase, schema, spoken) {
    const parts = phrase.trim().split(/\s+/)
    const values = {}
    let at = 0, equal = 0
    for (const [i, part] of parts.entries()) {
      const name = /^\{(.+)\}$/.exec(part)?.[1]
      if (name === undefined) {
        for (const word of words(part)) if (spoken[at++] !== word) return
        ++equal
        continue
      }
      if (at >= spoken.length) return
      const capture = schema?.[name] ?? { type: "text" }
      const found = capture.type !== "text" ? matchers[capture.type]?.(capture, spoken, at)
        : i === parts.length - 1 ? [spoken.slice(at).join(" "), spoken.length - at] : undefined
      if (!found) return
      values[name] = found[0]
      at += found[1]
    }
    return at === spoken.length ? { values, equal } : undefined
  }
  // A command for this app or this site wins over a command for all.
  function scope(when, context) {
    if (!when) return 0
    if (typeof when.application === "string") {
      const wanted = when.application.trim().toLowerCase()
      return wanted && (context.application ?? "").toLowerCase().includes(wanted) ? 10000 : undefined
    }
    const wanted = String(when.browserHost ?? "").trim().toLowerCase(), host = (context.browserHost ?? "").toLowerCase()
    return wanted && (host === wanted || host.endsWith(wanted.startsWith(".") ? wanted : `.${wanted}`)) ? 10000 : undefined
  }

  // --- The config -------------------------------------------------------------------------------------------

  const kBuiltins = ["lowercase", "spongebob-case", "no-trailing-punctuation"]
  const commandModule = Object.freeze({ ...actions, ...captures, defineCexConfig: (config) => config, defineHexConfig: (config) => config })
  const modules = {
    "@cex/commands": commandModule, "@hex/commands": commandModule,
    util: { promisify, default: { promisify } },
    child_process: { exec, execFile, default: { exec, execFile } },
  }
  let transformations = {}, commands = {}

  const entries = (value, name, most) => {
    need(value === undefined || isRecord(value), `${name} must be an object`)
    const list = Object.entries(value ?? {})
    need(list.length <= most, `Too many ${name} (max ${most})`)
    for (const [id, item] of list) need(isRecord(item), `${name}.${id} must be an object`)
    return list
  }

  function register(config) {
    need(isRecord(config), "The config's default export must be a Cex config object")
    for (const [id, { name, transform, timeout }] of entries(config.transformations, "transformations", 128)) {
      need(!kBuiltins.includes(id), `Transformation id conflicts with built-in: ${id}`)
      need(typeof name === "string", `transformations.${id}.name must be a string`)
      need(typeof transform === "function", `transformations.${id}.transform must be a function`)
      need(timeout === undefined || (Number.isInteger(timeout) && timeout >= 1 && timeout <= 60000), `transformations.${id}.timeout must be whole milliseconds from 1 to 60000`)
    }
    for (const [id, { phrases, action, run, when }] of entries(config.commands, "commands", 256)) {
      need(Array.isArray(phrases) && phrases.length > 0, `commands.${id}.phrases must be a non-empty array`)
      need(phrases.every(isText), `commands.${id}.phrases must contain non-empty strings`)
      need(action !== undefined || run !== undefined, `commands.${id} requires action or run`)
      need(action === undefined || run === undefined, `commands.${id} cannot set both action and run`)
      need(when === undefined || isRecord(when), `commands.${id}.when must be an object`)
      if (action !== undefined) checked(action)
    }
    transformations = config.transformations ?? {}
    commands = config.commands ?? {}
    return {
      transformations: Object.entries(transformations).map(([id, { name, timeout = 0 }]) => ({ id, name, timeout })),
      commands: Object.entries(commands).map(([id, { phrases }]) => ({ id, phrases })),
    }
  }

  const files = new Map()
  function open(name) {
    if (Object.hasOwn(modules, name)) return modules[name]
    const { imports, run } = files.get(name)
    run((other) => open(imports[other]), modules[name] = {})
    return modules[name]
  }

  const calls = {
    async load() {
      return JSON.stringify(register(open(files.keys().next().value).default))
    },
    async transform(id, text, context) {
      need(Object.hasOwn(transformations, id), `Unknown transformation: ${id}`)
      const result = await transformations[id].transform(text, Object.freeze(JSON.parse(context)))
      need(typeof result === "string", `Transformation ${id} did not return a string`)
      return result
    },
    async command(phrase, context) {
      context = Object.freeze(JSON.parse(context))
      const spoken = words(phrase)
      let best
      for (const [id, command] of Object.entries(commands)) {
        const base = scope(command.when, context)
        if (base === undefined || spoken.length === 0) continue
        for (const pattern of command.phrases) {
          const found = match(pattern, command.captures, spoken)
          if (found && !(best?.score >= base + found.equal)) best = { id, command, captures: Object.freeze(found.values), score: base + found.equal }
        }
      }
      if (!best) return "{}"
      const queue = []
      const hex = Object.freeze(Object.fromEntries(Object.entries(actions).map(([name, make]) => [name, async (value) => { queue.push(checked(make(value))) }])))
      const { action, run } = best.command
      const result = action ?? (typeof run === "function" ? await run({ hex, cex: hex, context, captures: best.captures }) : run)
      if (result != null) queue.push(...[result].flat().map(checked))
      return JSON.stringify({ command: best.id, actions: queue })
    },
  }

  return (event, id, ...values) => {
    const failed = (error) => native("error", id, describe(error))
    if (event === "file") {
      const [name, imports, run] = values
      files.set(name, { imports: JSON.parse(imports), run })
    } else if (event === "reply") {
      const done = waiting.get(id)
      waiting.delete(id)
      done?.(...values)
    } else if (event === "failed") {
      failed(values[0])
    } else {
      calls[event](...values).then((result) => native("result", id, result), failed)
    }
  }
}
