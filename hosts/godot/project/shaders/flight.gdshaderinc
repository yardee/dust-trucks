// The path of a piece of spray, see dt_spray.h for what the columns of its transform hold, and the light it gets.
// Spray is lit by hand: many layers lie over each other and the lights and the fog of the engine would cost too much.

uniform float now;     // s
uniform vec3 carrier;  // m/s, the velocity of the camera, about that of the truck
uniform mat4 to_body;  // of the truck
uniform vec3 to_sun = vec3(0.0, 1.0, 0.0);  // in the world
uniform vec3 sun_light = vec3(1.0);
uniform vec3 sky_light = vec3(0.42, 0.47, 0.52);

const vec3 TRUCK_MIDDLE = vec3(0.0, 0.0, 0.1);
const vec3 TRUCK_HALF = vec3(1.25, 0.85, 2.5);

struct Flight {
	vec3 position;
	vec3 velocity;
	float age;
	float share;  // of its life
	bool alive;
};

Flight start_of(mat4 piece) {
	Flight f;
	f.age = now - piece[1].x;
	f.alive = f.age >= 0.0 && now < piece[1].y;
	f.share = clamp(f.age / max(piece[1].y - piece[1].x, 0.001), 0.0, 1.0);
	return f;
}

// Mud: the air holds it back with the square of its speed, so it leaves fast, slows down soon and falls like a stone.
// The same as DtSpray::fall.
Flight fall_of(mat4 piece) {
	const float GRAVITY = 9.81;
	Flight f = start_of(piece);
	float drag = piece[2].x;
	float age = max(f.age, 0.0);
	float speed = max(length(piece[0].xyz), 0.01);
	float slowed = 1.0 + drag * speed * age;
	float terminal = sqrt(GRAVITY / drag);
	float late = GRAVITY * age / terminal;
	f.velocity = piece[0].xyz / slowed - vec3(0.0, terminal * tanh(late), 0.0);
	f.position = piece[3].xyz + piece[0].xyz * log(slowed) / (drag * speed) - vec3(0.0, log(cosh(late)) / drag, 0.0);
	return f;
}

// Dust and mist hang in the air and drift with it.
Flight flight_of(mat4 piece, float gravity, vec3 wind) {
	Flight f = start_of(piece);
	float drag = piece[2].x;
	float decay = exp(-drag * f.age);
	vec3 terminal = wind - vec3(0.0, gravity / drag, 0.0);
	f.velocity = terminal + (piece[0].xyz - terminal) * decay;
	f.position = piece[3].xyz + terminal * f.age + (piece[0].xyz - terminal) * (1.0 - decay) / drag;
	return f;
}

// Share of the sun that passes the truck on its way to a point, with the truck as an egg.
float sun_past_truck(vec3 at) {
	vec3 from = ((to_body * vec4(at, 1.0)).xyz - TRUCK_MIDDLE) / TRUCK_HALF;
	vec3 way = normalize(mat3(to_body) * to_sun / TRUCK_HALF);
	vec3 nearest = from + way * max(-dot(from, way), 0.0);
	return smoothstep(0.65, 1.1, length(nearest));
}
