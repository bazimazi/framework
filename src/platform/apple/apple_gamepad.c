// apple_gamepad.c: gamepads on macOS and iOS through GameController (task 3-42 on macOS, shared
// with iOS by task 3-45a). One reader for both: GCController's controllers with an extended
// gamepad profile, the first BMF_GAMEPAD_MAX in GCController's order, read every poll on the main
// thread (only while a window is open, as on every platform; the windows call it from
// bmf_platform_poll_events). The values become bmf pads through macos_input.c's pure rules
// (bmf_macos_pad: XInput's dead zones and trigger threshold; bmf_apple_pads_changes: one CONNECTED
// or DISCONNECTED event per slot that changed), tested in every test runner. GameController's
// connection notifications use the main dispatch queue, which both pumps service (macOS:
// nextEventMatchingMask in the default mode; iOS: CFRunLoopRunInMode in the default mode); the
// framework is linked on both (apple_imports.txt). The iOS Info.plist declares the extended
// gamepad profile (GCSupportedGameControllers, build.c).

// One button of a GameController profile element: isPressed (0 for a missing element).
static b32 apple_gamepad_pressed(apple_id element) { return element && apple_msg_bool(element, apple_objc_sel(APPLE_SEL_isPressed)) != 0; }
static f32 apple_gamepad_value(apple_id element) { return element ? apple_msg_f32(element, apple_objc_sel(APPLE_SEL_value)) : 0.0f; }
static apple_id apple_gamepad_get(apple_id object, apple_selector s) { return object ? apple_msg_id(object, apple_objc_sel(s)) : 0; }

// Reads every pad into `pads` and pushes the connection changes into the platform queue. Inside
// the caller's autorelease pool.
static void apple_gamepad_poll(bmf_gamepad pads[BMF_GAMEPAD_MAX]) {
    if (!apple_objc_class(APPLE_CLASS_GCController)) return;
    apple_id list = apple_msg_id(apple_objc_class(APPLE_CLASS_GCController), apple_objc_sel(APPLE_SEL_controllers));
    u64 count = list ? apple_msg_u64(list, apple_objc_sel(APPLE_SEL_count)) : 0;
    i32 slot = 0;
    bmf_gamepad next[BMF_GAMEPAD_MAX];
    bmf_memset(next, 0, sizeof next);
    for (u64 i = 0; i < count && slot < BMF_GAMEPAD_MAX; i++) {
        apple_id pad = apple_gamepad_get(apple_msg_id_u64(list, apple_objc_sel(APPLE_SEL_objectAtIndex_), i), APPLE_SEL_extendedGamepad);
        if (!pad) continue;
        bmf_macos_pad_values v;
        bmf_memset(&v, 0, sizeof v);
        v.a = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_buttonA));
        v.b = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_buttonB));
        v.x = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_buttonX));
        v.y = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_buttonY));
        v.left_shoulder = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_leftShoulder));
        v.right_shoulder = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_rightShoulder));
        v.options = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_buttonOptions));
        v.menu = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_buttonMenu));
        v.left_thumb = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_leftThumbstickButton));
        v.right_thumb = apple_gamepad_pressed(apple_gamepad_get(pad, APPLE_SEL_rightThumbstickButton));
        apple_id dpad = apple_gamepad_get(pad, APPLE_SEL_dpad);
        v.dpad_up = apple_gamepad_pressed(apple_gamepad_get(dpad, APPLE_SEL_up));
        v.dpad_down = apple_gamepad_pressed(apple_gamepad_get(dpad, APPLE_SEL_down));
        v.dpad_left = apple_gamepad_pressed(apple_gamepad_get(dpad, APPLE_SEL_left));
        v.dpad_right = apple_gamepad_pressed(apple_gamepad_get(dpad, APPLE_SEL_right));
        apple_id left = apple_gamepad_get(pad, APPLE_SEL_leftThumbstick), right = apple_gamepad_get(pad, APPLE_SEL_rightThumbstick);
        v.left_x = apple_gamepad_value(apple_gamepad_get(left, APPLE_SEL_xAxis));
        v.left_y = apple_gamepad_value(apple_gamepad_get(left, APPLE_SEL_yAxis));
        v.right_x = apple_gamepad_value(apple_gamepad_get(right, APPLE_SEL_xAxis));
        v.right_y = apple_gamepad_value(apple_gamepad_get(right, APPLE_SEL_yAxis));
        v.left_trigger = apple_gamepad_value(apple_gamepad_get(pad, APPLE_SEL_leftTrigger));
        v.right_trigger = apple_gamepad_value(apple_gamepad_get(pad, APPLE_SEL_rightTrigger));
        next[slot++] = bmf_macos_pad(&v);
    }
    bmf_event events[BMF_GAMEPAD_MAX];
    i32 changes = bmf_apple_pads_changes(pads, next, events);
    for (i32 e = 0; e < changes; e++) platform_event_push(&events[e]);
    bmf_memcpy(pads, next, sizeof next);
}
