// Kinds: 0 mouse button pressed, 1 mouse button released, 2 wheel, 3 hook disabled by the system.
export type OnInput = (kind: number, button: number, windowId: number) => void

declare const probe: {
  // True when this system has the global input hook introduced in API 26.1.0.
  hasHook(): boolean
  // Swallows the back and forward buttons everywhere. Returns an Input_Result code, 0 on success.
  start(onInput: OnInput): number
  stop(): number
  // Presses the key codes in order and releases them in reverse. Returns 0 when queued,
  // otherwise an Input_Result code. An empty list only requests the system permission.
  send(codes: number[]): number
}
export default probe
