// Spectra3D Script - standard library (files, time, json, math)
#ifndef SPS_STDLIB_H
#define SPS_STDLIB_H

#include "internal/value.h"

Value sps_read_file(VM* vm, int argc, Value* args, void* user);
Value sps_write_file(VM* vm, int argc, Value* args, void* user);
Value sps_append_file(VM* vm, int argc, Value* args, void* user);
Value sps_file_exists(VM* vm, int argc, Value* args, void* user);
Value sps_delete_file(VM* vm, int argc, Value* args, void* user);
Value sps_file_size(VM* vm, int argc, Value* args, void* user);
Value sps_list_dir(VM* vm, int argc, Value* args, void* user);
Value sps_make_dir(VM* vm, int argc, Value* args, void* user);

Value sps_time(VM* vm, int argc, Value* args, void* user);
Value sps_now(VM* vm, int argc, Value* args, void* user);
Value sps_sleep(VM* vm, int argc, Value* args, void* user);

Value sps_json_parse(VM* vm, int argc, Value* args, void* user);
Value sps_json_parse_text(VM* vm, const char* text, size_t length, bool* ok);
Value sps_json_stringify(VM* vm, int argc, Value* args, void* user);
Value sps_json_pretty(VM* vm, int argc, Value* args, void* user);

// the SPL format of Spectra3D
Value spl_builtin_parse(VM* vm, int argc, Value* args, void* user);
Value spl_builtin_stringify(VM* vm, int argc, Value* args, void* user);
Value spl_builtin_pretty(VM* vm, int argc, Value* args, void* user);
Value spl_builtin_load(VM* vm, int argc, Value* args, void* user);
Value spl_builtin_save(VM* vm, int argc, Value* args, void* user);

// the collections, the formats and the assertions
Value sps_zip(VM* vm, int argc, Value* args, void* user);
Value sps_unique(VM* vm, int argc, Value* args, void* user);
Value sps_flatten(VM* vm, int argc, Value* args, void* user);
Value sps_sort_by(VM* vm, int argc, Value* args, void* user);
Value sps_merge(VM* vm, int argc, Value* args, void* user);
Value sps_deep_copy(VM* vm, int argc, Value* args, void* user);
Value sps_first(VM* vm, int argc, Value* args, void* user);
Value sps_last(VM* vm, int argc, Value* args, void* user);
Value sps_take(VM* vm, int argc, Value* args, void* user);
Value sps_skip(VM* vm, int argc, Value* args, void* user);
Value sps_index_of(VM* vm, int argc, Value* args, void* user);
Value sps_to_hex(VM* vm, int argc, Value* args, void* user);
Value sps_to_binary(VM* vm, int argc, Value* args, void* user);
Value sps_to_fixed(VM* vm, int argc, Value* args, void* user);
Value sps_pad_start(VM* vm, int argc, Value* args, void* user);
Value sps_pad_end(VM* vm, int argc, Value* args, void* user);
Value sps_char_code(VM* vm, int argc, Value* args, void* user);
Value sps_from_char_code(VM* vm, int argc, Value* args, void* user);
Value sps_assert(VM* vm, int argc, Value* args, void* user);
Value sps_assert_equal(VM* vm, int argc, Value* args, void* user);

// the regular expressions
Value sps_regex_new(VM* vm, int argc, Value* args, void* user);
Value sps_regex_match(VM* vm, int argc, Value* args, void* user);
Value sps_regex_test(VM* vm, int argc, Value* args, void* user);
Value sps_regex_search(VM* vm, int argc, Value* args, void* user);
Value sps_regex_replace(VM* vm, int argc, Value* args, void* user);
Value sps_regex_split(VM* vm, int argc, Value* args, void* user);
Value sps_regex_group_count(VM* vm, int argc, Value* args, void* user);

// the Result
Value sps_result_ok(VM* vm, int argc, Value* args, void* user);
Value sps_result_error(VM* vm, int argc, Value* args, void* user);
Value sps_is_ok(VM* vm, int argc, Value* args, void* user);
Value sps_is_error(VM* vm, int argc, Value* args, void* user);
Value sps_unwrap(VM* vm, int argc, Value* args, void* user);
Value sps_unwrap_or(VM* vm, int argc, Value* args, void* user);

// the functions of the collections
Value sps_map(VM* vm, int argc, Value* args, void* user);
Value sps_filter(VM* vm, int argc, Value* args, void* user);
Value sps_reduce(VM* vm, int argc, Value* args, void* user);

Value sps_sqrt(VM* vm, int argc, Value* args, void* user);
Value sps_sin(VM* vm, int argc, Value* args, void* user);
Value sps_cos(VM* vm, int argc, Value* args, void* user);
Value sps_tan(VM* vm, int argc, Value* args, void* user);
Value sps_atan2(VM* vm, int argc, Value* args, void* user);
Value sps_pow(VM* vm, int argc, Value* args, void* user);
Value sps_math_pi(VM* vm, int argc, Value* args, void* user);
Value sps_math_e(VM* vm, int argc, Value* args, void* user);

// physics
Value sps_physics_force(VM* vm, int argc, Value* args, void* user);
Value sps_physics_thrust(VM* vm, int argc, Value* args, void* user);
Value sps_physics_velocity(VM* vm, int argc, Value* args, void* user);
Value sps_physics_calc_time(VM* vm, int argc, Value* args, void* user);
Value sps_physics_distance(VM* vm, int argc, Value* args, void* user);
Value sps_physics_acceleration(VM* vm, int argc, Value* args, void* user);

// geometry
Value sps_geometry_circle_area(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_circle_circumference(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_sphere_volume(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_sphere_surface_area(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_cube_volume(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_cube_surface_area(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_rectangle_area(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_triangle_area(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_cylinder_volume(VM* vm, int argc, Value* args, void* user);
Value sps_geometry_cylinder_surface_area(VM* vm, int argc, Value* args, void* user);
Value sps_floor(VM* vm, int argc, Value* args, void* user);
Value sps_ceil(VM* vm, int argc, Value* args, void* user);
Value sps_round(VM* vm, int argc, Value* args, void* user);

// trigonometry
Value sps_asin(VM* vm, int argc, Value* args, void* user);
Value sps_acos(VM* vm, int argc, Value* args, void* user);
Value sps_atan(VM* vm, int argc, Value* args, void* user);
Value sps_sinh(VM* vm, int argc, Value* args, void* user);
Value sps_cosh(VM* vm, int argc, Value* args, void* user);
Value sps_tanh(VM* vm, int argc, Value* args, void* user);

// logarithms and exponentials
Value sps_exp(VM* vm, int argc, Value* args, void* user);
Value sps_exp2(VM* vm, int argc, Value* args, void* user);
Value sps_log(VM* vm, int argc, Value* args, void* user);
Value sps_log10(VM* vm, int argc, Value* args, void* user);
Value sps_log2(VM* vm, int argc, Value* args, void* user);

// number theory
Value sps_gcd(VM* vm, int argc, Value* args, void* user);
Value sps_lcm(VM* vm, int argc, Value* args, void* user);
Value sps_is_prime(VM* vm, int argc, Value* args, void* user);
Value sps_factorial(VM* vm, int argc, Value* args, void* user);

// statistics
Value sps_mean(VM* vm, int argc, Value* args, void* user);
Value sps_median(VM* vm, int argc, Value* args, void* user);

// constants
Value sps_math_tau(VM* vm, int argc, Value* args, void* user);
Value sps_math_inf(VM* vm, int argc, Value* args, void* user);
Value sps_math_nan(VM* vm, int argc, Value* args, void* user);

Value sps_seed(VM* vm, int argc, Value* args, void* user);
Value sps_random(VM* vm, int argc, Value* args, void* user);
Value sps_random_range(VM* vm, int argc, Value* args, void* user);

// testtime: automatic execution time measurement
Value sps_testtime_init(VM* vm, int argc, Value* args, void* user);
void  sps_testtime_report(void);

// formatting: "{}", "{0}", "{name}" and the format specs like ":>10.2f"
ObjString* sps_format_value(VM* vm, Value value, const char* spec, int spec_length);
ObjString* sps_format_template(VM* vm, const char* text, int length, Value* args, int argc);
Value sps_builtin_format(VM* vm, int argc, Value* args, void* user);
Value sps_method_format(VM* vm, int argc, Value* args, void* user);

// ASCII art print variants
Value sps_print_box(VM* vm, int argc, Value* args, void* user);
Value sps_print_banner(VM* vm, int argc, Value* args, void* user);
Value sps_print_table(VM* vm, int argc, Value* args, void* user);
Value sps_print_progress_bar(VM* vm, int argc, Value* args, void* user);
Value sps_print_tree(VM* vm, int argc, Value* args, void* user);
Value sps_print_chart(VM* vm, int argc, Value* args, void* user);

// colored print functions
Value sps_print_red(VM* vm, int argc, Value* args, void* user);
Value sps_print_green(VM* vm, int argc, Value* args, void* user);
Value sps_print_yellow(VM* vm, int argc, Value* args, void* user);
Value sps_print_blue(VM* vm, int argc, Value* args, void* user);
Value sps_print_cyan(VM* vm, int argc, Value* args, void* user);
Value sps_print_magenta(VM* vm, int argc, Value* args, void* user);
Value sps_print_bold(VM* vm, int argc, Value* args, void* user);
Value sps_print_colored(VM* vm, int argc, Value* args, void* user);

// game math, collections, files/paths and encodings (core stdlib)
Value sps_clamp(VM* vm, int argc, Value* args, void* user);
Value sps_lerp(VM* vm, int argc, Value* args, void* user);
Value sps_inv_lerp(VM* vm, int argc, Value* args, void* user);
Value sps_remap(VM* vm, int argc, Value* args, void* user);
Value sps_move_towards(VM* vm, int argc, Value* args, void* user);
Value sps_wrap(VM* vm, int argc, Value* args, void* user);
Value sps_repeat(VM* vm, int argc, Value* args, void* user);
Value sps_sign(VM* vm, int argc, Value* args, void* user);
Value sps_smoothstep(VM* vm, int argc, Value* args, void* user);
Value sps_ping_pong(VM* vm, int argc, Value* args, void* user);
Value sps_fract(VM* vm, int argc, Value* args, void* user);
Value sps_deg_to_rad(VM* vm, int argc, Value* args, void* user);
Value sps_rad_to_deg(VM* vm, int argc, Value* args, void* user);
Value sps_angle_lerp(VM* vm, int argc, Value* args, void* user);
Value sps_move_towards_angle(VM* vm, int argc, Value* args, void* user);
Value sps_randf_range(VM* vm, int argc, Value* args, void* user);
Value sps_rand_choice(VM* vm, int argc, Value* args, void* user);
Value sps_shuffle(VM* vm, int argc, Value* args, void* user);
Value sps_random_point(VM* vm, int argc, Value* args, void* user);
Value sps_noise2(VM* vm, int argc, Value* args, void* user);
Value sps_fbm2(VM* vm, int argc, Value* args, void* user);
Value sps_enumerate(VM* vm, int argc, Value* args, void* user);
Value sps_any(VM* vm, int argc, Value* args, void* user);
Value sps_all(VM* vm, int argc, Value* args, void* user);
Value sps_reversed(VM* vm, int argc, Value* args, void* user);
Value sps_sorted(VM* vm, int argc, Value* args, void* user);
Value sps_min_by(VM* vm, int argc, Value* args, void* user);
Value sps_max_by(VM* vm, int argc, Value* args, void* user);
Value sps_group_by(VM* vm, int argc, Value* args, void* user);
Value sps_count_by(VM* vm, int argc, Value* args, void* user);
Value sps_load_json(VM* vm, int argc, Value* args, void* user);
Value sps_save_json(VM* vm, int argc, Value* args, void* user);
Value sps_read_lines(VM* vm, int argc, Value* args, void* user);
Value sps_path_join(VM* vm, int argc, Value* args, void* user);
Value sps_path_dir(VM* vm, int argc, Value* args, void* user);
Value sps_path_name(VM* vm, int argc, Value* args, void* user);
Value sps_path_ext(VM* vm, int argc, Value* args, void* user);
Value sps_is_dir(VM* vm, int argc, Value* args, void* user);
Value sps_cwd(VM* vm, int argc, Value* args, void* user);
Value sps_list_files_recursive(VM* vm, int argc, Value* args, void* user);
Value sps_hash(VM* vm, int argc, Value* args, void* user);
Value sps_base64_encode(VM* vm, int argc, Value* args, void* user);
Value sps_base64_decode(VM* vm, int argc, Value* args, void* user);
Value sps_hex_encode(VM* vm, int argc, Value* args, void* user);
Value sps_hex_decode(VM* vm, int argc, Value* args, void* user);

// Parses a HEX color string into RGB components.
// Accepts "#RRGGBB", "RRGGBB", "#RGB", "RGB". Returns false on failure.
bool parse_hex_color(const char* text, int* r, int* g, int* b);

#endif /* SPS_STDLIB_H */
