#!/usr/bin/env python3
"""Write userland/libdom/gpu_tables.inc from Chrome 159's capture.

The families (libdom/families.c) are made from this table on the first touch
of any of their names. A row is an interface: its name, its parent, its
constructor's length, whether it constructs, its family, and its prototype's
members. The capture (tools/gpu_captures/) gives everything but whether an
interface constructs: its `new` row calls the constructor with no argument,
which an Illegal constructor and a constructor with a required argument both
refuse with a TypeError, so the interfaces that construct are named here.

    gen_gpu_tables.py            write the table
    gen_gpu_tables.py --print    print it, writing nothing (the test's way)
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CAPTURE = ROOT / 'tools/gpu_captures/chrome159_m2a2.txt'
OUT = ROOT / 'userland/libdom/gpu_tables.inc'

# Each family's interfaces. A family is made whole on the first touch of any
# of its names, so a name joins the family whose objects it is made with.
FAMILIES = {
    'D_FAMILY_WEBGL': [
        'WebGLObject', 'WebGLBuffer', 'WebGLFramebuffer', 'WebGLProgram', 'WebGLQuery',
        'WebGLRenderbuffer', 'WebGLSampler', 'WebGLShader', 'WebGLSync', 'WebGLTexture',
        'WebGLTransformFeedback', 'WebGLVertexArrayObject', 'WebGLContextEvent',
    ],
}
# The interfaces that construct (see above).
CONSTRUCTS = {'WebGLContextEvent'}
# Parents that are no family's: interfaces every realm has from its install.
OUTSIDE = {'Event'}


def rows(realm='top'):
    table = {}
    for line in CAPTURE.read_text().splitlines():
        parts = line.split('|', 4)
        if len(parts) == 5 and parts[0] == realm:
            table.setdefault((parts[1], parts[2]), []).append((parts[3], parts[4]))
    return table


def interface(table, name):
    ctor = dict(table.get(('ctor', name), []))
    if 'name-length' not in ctor or 'parent' not in ctor:
        sys.exit('gen_gpu_tables: the capture has no constructor rows for ' + name)
    m = re.fullmatch(r'name="([A-Za-z0-9]+)" length=(\d+)', ctor['name-length'])
    if not m or m.group(1) != name:
        sys.exit('gen_gpu_tables: ' + name + "'s name-length row: " + ctor['name-length'])
    length = int(m.group(2))
    p = re.fullmatch(r'function name="([A-Za-z0-9]+)" length=\d+', ctor['parent'])
    parent = p.group(1) if p else None
    if parent is None and ctor['parent'] != 'Function.prototype':
        sys.exit('gen_gpu_tables: ' + name + "'s parent row: " + ctor['parent'])
    proto = table.get(('proto', name), [])
    pparent = dict(proto).get('(parent)')
    if pparent != (parent + '.prototype' if parent else 'Object.prototype'):
        sys.exit('gen_gpu_tables: ' + name + "'s prototype's parent is " + str(pparent))
    members = []
    for key, value in proto:
        if key in ('(parent)', '@@toStringTag', 'constructor'):
            continue
        members.append(member(name, key, value))
    for key, value in table.get(('static', name), []):
        members.append(member(name, key, value, static=True))
    return {'name': name, 'parent': parent, 'length': length, 'members': members}


# A member is one of the shapes WebIDL gives a prototype or an interface
# object, each with the descriptor WebIDL gives it, so a row needs no flags:
# an attribute's accessors and an operation are enumerable and configurable
# (an operation writable too), a constant is enumerable and neither writable
# nor configurable. Anything else in the capture stops the generator.
def member(owner, key, value, static=False):
    m = re.fullmatch(r'accessor get="get ([A-Za-z0-9_]+)" set=(n|"set [A-Za-z0-9_]+") e=y c=y', value)
    if m and m.group(1) == key and not static:
        return (key, 'D_GPU_GETTER' if m.group(2) == 'n' else 'D_GPU_GETSET', 0, None)
    m = re.fullmatch(r'data w=y e=y c=y fn name="([A-Za-z0-9_]+)" length=(\d+)', value)
    if m and m.group(1) == key and not static:
        return (key, 'D_GPU_METHOD', int(m.group(2)), None)
    m = re.fullmatch(r'data w=n e=y c=n number (-?[0-9.e+]+)', value)
    if m:
        return (key, 'D_GPU_STATIC_CONSTANT' if static else 'D_GPU_CONSTANT', 0, m.group(1))
    sys.exit('gen_gpu_tables: ' + owner + '.' + key + ' is a member this table cannot say: ' + value)


def generate():
    table = rows()
    made = {}
    order = []
    for family, names in FAMILIES.items():
        for name in names:
            made[name] = (family, interface(table, name))
    # Each interface after its parent, so a family is made in one pass.
    def place(name):
        if name in order:
            return
        parent = made[name][1]['parent']
        if parent and parent not in OUTSIDE:
            if parent not in made or made[parent][0] != made[name][0]:
                sys.exit('gen_gpu_tables: ' + name + "'s parent " + parent + ' is not in its family')
            place(parent)
        order.append(name)
    for names in FAMILIES.values():
        for name in names:
            place(name)
    out = ['/* Generated by tools/gen_gpu_tables.py from tools/gpu_captures/chrome159_m2a2.txt:',
           ' * do not edit. The families\' interfaces, each after its parent, and their',
           ' * members in the capture\'s order (families.c reads it). */',
           'static const DGpuMember kGpuMembers[] = {']
    first = {}
    count = 0
    for name in order:
        first[name] = count
        for key, kind, length, value in made[name][1]['members']:
            out.append('    {"%s", %s, %d, %s},' % (key, kind, length, value or '0'))
            count += 1
    if count == 0:
        out.append('    {NULL, 0, 0, 0},')
    out.append('};')
    out.append('static const DGpuInterface kGpuInterfaces[] = {')
    for name in order:
        family, row = made[name]
        parent = '"%s"' % row['parent'] if row['parent'] else 'NULL'
        out.append('    {"%s", %s, %d, %s, %s, %d, %d},' % (name, parent, row['length'],
                                                       'true' if name in CONSTRUCTS else 'false', family,
                                                       first[name], len(row['members'])))
    out.append('};')
    return '\n'.join(out) + '\n'


if __name__ == '__main__':
    text = generate()
    if len(sys.argv) > 1 and sys.argv[1] == '--print':
        sys.stdout.write(text)
    else:
        OUT.write_text(text)
