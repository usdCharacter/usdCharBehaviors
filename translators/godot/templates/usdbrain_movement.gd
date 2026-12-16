extends CharacterBody3D
## usdBrain capsule locomotion, written by brainxlate (the Godot
## translator). The brain node computes the velocity the brain's
## Locomotion asks for (its move slot times maxSpeed, clamped, approached
## at maxAccel per tick) and hands it here once per tick while the output
## is active; an inactive output stops the body.
##
## Regenerated on every export.


func brain_move(v: Vector3, _dt: float) -> void:
    velocity = v
    move_and_slide()


func brain_stop() -> void:
    velocity = Vector3.ZERO
