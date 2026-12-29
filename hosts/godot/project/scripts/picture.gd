# How the scene is turned into a picture.
extends RefCounted


# The angle in rad that one drawn pixel covers in the middle of the picture. `height` is that of the window and `scale`
# the share of it that is drawn before the picture is enlarged.
static func pixel_angle(fov_deg: float, height: int, scale: float) -> float:
	return 2.0 * tan(deg_to_rad(fov_deg) / 2.0) / (height * scale)
