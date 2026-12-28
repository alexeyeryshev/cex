// Types for Cex config scripts. Managed by Cex, edit cex.config.ts instead.
declare module "@cex/commands" {
  export type Modifier = "command" | "control" | "option" | "shift"
  export type NativeAction =
    | { readonly type: "openUrl", readonly url: string }
    | { readonly type: "openApplication", readonly application: string }
    | { readonly type: "openPath", readonly path: string }
    | { readonly type: "press", readonly key: string, readonly modifiers?: readonly Modifier[], readonly repeat?: number }
    | { readonly type: "typeText", readonly text: string }
  export interface PressOptions {
    readonly key: string
    readonly modifiers?: readonly Modifier[]
    readonly repeat?: number
  }
  export function openUrl(url: string): NativeAction
  export function openApplication(application: string): NativeAction
  export function openPath(path: string): NativeAction
  export function press(input: string | PressOptions): NativeAction
  export function typeText(text: string): NativeAction
  export interface Cex {
    readonly openUrl: (url: string) => Promise<void>
    readonly openApplication: (application: string) => Promise<void>
    readonly openPath: (path: string) => Promise<void>
    readonly press: (input: string | PressOptions) => Promise<void>
    readonly typeText: (text: string) => Promise<void>
  }
  export interface DigitCapture { readonly type: "digit", readonly min: number, readonly max: number }
  export interface LetterCapture { readonly type: "letter" }
  export interface TextCapture { readonly type: "text" }
  export interface ChoiceCapture { readonly type: "choice", readonly choices: Readonly<Record<string, readonly string[]>> }
  export type AtomicCaptureDescriptor = DigitCapture | LetterCapture | ChoiceCapture
  export interface UnionCapture { readonly type: "union", readonly members: readonly AtomicCaptureDescriptor[] }
  export type CaptureDescriptor = AtomicCaptureDescriptor | UnionCapture | TextCapture
  export function digit(options?: { readonly min?: number, readonly max?: number }): DigitCapture
  export function letter(): LetterCapture
  export function text(): TextCapture
  export function choice(values: readonly string[] | Readonly<Record<string, readonly string[]>>): ChoiceCapture
  export function union(...members: readonly (AtomicCaptureDescriptor | UnionCapture)[]): UnionCapture
  export interface HandlerContext {
    readonly source?: "dictation" | "typed-text"
    readonly application?: string
    readonly browserHost?: string
    readonly browserUrl?: string
    readonly windowTitle?: string
  }
  export interface HandlerArguments {
    readonly cex: Cex
    readonly context: HandlerContext
    readonly captures: Readonly<Record<string, string | number>>
  }
  export type HandlerResult = void | NativeAction | readonly NativeAction[]
  export type Handler = (args: HandlerArguments) => HandlerResult | Promise<HandlerResult>
  export type Transformation = (text: string, context: HandlerContext) => string | Promise<string>
  export interface TransformationDefinition {
    readonly name: string
    readonly description?: string
    readonly transform: Transformation
    readonly timeout?: number
  }
  export interface CommandDefinition {
    readonly phrases: readonly [string, ...string[]]
    readonly group?: string
    readonly description?: string
    readonly when?: { readonly application: string } | { readonly browserHost: string }
    readonly captures?: Readonly<Record<string, CaptureDescriptor>>
    readonly action?: NativeAction
    readonly run?: NativeAction | Handler
  }
  export interface DictationProtocolConfig {
    readonly start: readonly [string, ...string[]]
    readonly stop: readonly [string, ...string[]]
    readonly send: readonly [string, ...string[]]
    readonly cancel: readonly [string, ...string[]]
  }
  export interface CexConfig {
    readonly dictation?: DictationProtocolConfig
    readonly transformations?: Readonly<Record<string, TransformationDefinition>>
    readonly commands?: Readonly<Record<string, CommandDefinition>>
  }
  export function defineCexConfig<T extends CexConfig>(config: T): T
}
