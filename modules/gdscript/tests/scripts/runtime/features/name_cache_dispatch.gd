# Named calls and property access through the VM name cache must give the same results as the
# uncached lookups, while receivers of different scripts and native classes share call sites.

class Base:
	var plain := 1
	var typed_int: int = 2
	var with_getter: int:
		get:
			return plain * 10
	var with_setter: int = 0:
		set(value):
			with_setter = value + 100
	const KIND := "base"
	signal pinged
	static var shared := "static"

	func who() -> String:
		return "Base"

	func only_base() -> String:
		return "only_base"

	func echo(value: Variant) -> Variant:
		return value

	static func make(tag: String) -> String:
		return "base_static_" + tag

	static func kind_of() -> String:
		return "base_kind"


class Derived extends Base:
	var extra := "extra"

	func who() -> String:
		return "Derived"

	static func kind_of() -> String:
		return "derived_kind"


class Other:
	var plain := "other_plain"

	func who() -> String:
		return "Other"


class Dynamic:
	var calls := 0

	func _get(property: StringName) -> Variant:
		if property == &"plain":
			calls += 1
			return "dynamic_%d" % calls
		return null

	func _set(property: StringName, value: Variant) -> bool:
		if property == &"plain":
			calls += 100
			return true
		return false


class ScriptNode extends Node:
	var own := 5

	func read_name() -> String:
		return name

	func rename(value: String) -> void:
		name = value


func call_who(target: Variant) -> String:
	return target.who()


func read_plain(target: Variant) -> Variant:
	return target.plain


func write_plain(target: Variant, value: Variant) -> void:
	target.plain = value


func test():
	var receivers: Array = [Base.new(), Derived.new(), Other.new(), Base.new(), Other.new(), Derived.new()]
	var line := ""
	for _pass in 3:
		for receiver: Variant in receivers:
			line += call_who(receiver) + " "
	print(line.strip_edges())

	line = ""
	for receiver: Variant in receivers:
		line += str(read_plain(receiver)) + " "
	print(line.strip_edges())

	# Getter and setter through another object.
	var base := Base.new()
	var derived := Derived.new()
	for target: Base in [base, derived, base]:
		target.plain = 3
		print(target.with_getter)
		target.with_setter = 7
		print(target.with_setter)
	print(derived.only_base())
	print(derived.extra)

	# A typed member converts on assignment; the cache must leave that to the uncached path.
	var untyped: Variant = base
	untyped.typed_int = 4.75
	print(untyped.typed_int, " ", typeof(untyped.typed_int) == TYPE_INT)

	# Constants, signals, static variables and methods read as properties.
	print(untyped.KIND)
	print(untyped.pinged is Signal)
	print(untyped.shared)
	print(untyped.who is Callable)

	# _get and _set answer for names the class does not declare.
	var dynamic := Dynamic.new()
	for _i in 3:
		print(read_plain(dynamic))
	write_plain(dynamic, 1)
	print(dynamic.calls)

	# Script objects with native properties and methods.
	var node := ScriptNode.new()
	node.name = "First"
	print(node.read_name())
	node.rename("Second")
	var as_variant: Variant = node
	print(as_variant.name)
	print(as_variant.get_name())
	print(as_variant.own)
	as_variant.own = 6
	print(node.own)
	var plain_node := Node.new()
	plain_node.name = "Plain"
	for target: Variant in [node, plain_node, node]:
		print(target.name, " ", target.get_class())

	# A call site seeing an object before and after its script changes.
	var swap := RefCounted.new()
	swap.set_script(Base)
	print(call_who(swap))
	swap.set_script(Other)
	print(call_who(swap))

	# Argument errors still report through the uncached rules.
	print(derived.echo("echo"))

	# Static functions called on the class, on a derived class and through an instance.
	var classes: Array = [Base, Derived, Base, Derived]
	line = ""
	for klass: Variant in classes:
		line += klass.kind_of() + " " + klass.make("x") + " "
	print(line.strip_edges())
	print(derived.kind_of())

	# Native objects with no script, behind untyped variables.
	var natives: Array = [Node.new(), Node3D.new(), RefCounted.new(), Node.new()]
	for native: Variant in natives:
		print(native.get_class(), " ", native.has_method("get_class"))
		if native is Node:
			native.name = "N_" + native.get_class()
			print(native.name)
	for native: Variant in natives:
		if native is Node:
			native.free()
	var spatial: Variant = Node3D.new()
	for _i in 2:
		spatial.position = spatial.position + Vector3(1, 2, 3)
	print(spatial.position)
	spatial.free()

	node.free()
	plain_node.free()
