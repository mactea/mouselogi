// Presses the key codes in order and releases them in reverse, in the background.
// Returns 0 when permitted and queued, otherwise an Input_Result error code.
// An empty list only requests the system permission.
declare const keys: { send(codes: number[]): number }
export default keys
