// The path of a piece of spray, see dt_spray.h for what the columns of its transform hold.

uniform float now;     // s
uniform vec3 carrier;  // m/s, the velocity of the camera, about that of the truck

struct Flight {
	vec3 position;
	vec3 velocity;
	float age;
	float share;  // of its life
	bool alive;
};

Flight flight_of(mat4 piece, float gravity, vec3 wind) {
	Flight f;
	f.age = now - piece[1].x;
	f.alive = f.age >= 0.0 && now < piece[1].y;
	f.share = clamp(f.age / max(piece[1].y - piece[1].x, 0.001), 0.0, 1.0);
	float drag = piece[2].x;
	float decay = exp(-drag * f.age);
	vec3 terminal = wind - vec3(0.0, gravity / drag, 0.0);
	f.velocity = terminal + (piece[0].xyz - terminal) * decay;
	f.position = piece[3].xyz + terminal * f.age + (piece[0].xyz - terminal) * (1.0 - decay) / drag;
	return f;
}
