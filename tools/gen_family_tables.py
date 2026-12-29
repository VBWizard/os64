#!/usr/bin/env python3
"""Write userland/libdom/family_tables.inc from Chrome 159's captures.

The families (libdom/families.c) are made from this table on the first touch
of any of their names. A row is an interface: its name, its parent, its
constructor's length, whether it constructs, its family, whether workers
have it, and its prototype's members, each saying whether workers have it.
The captures give everything but whether an interface constructs: a capture
calls the constructor with no argument, which an Illegal constructor and a
constructor with a required argument both refuse with a TypeError, so the
interfaces that construct are named here.

- WebGL's and WebGPU's come from tools/gpu_captures/chrome159_m2a2.txt, its
  top window's rows. Workers have every one of them, as the families' names
  are installed in a worker too. Five of WebGPU's names are no interface but
  an object of constants, a WebIDL namespace, whose rows are its members.
- Trusted Types' come from tools/tt_captures/chrome159_tt.txt, the shape
  section of its window and of its dedicated worker: an interface or member
  is a worker's when the worker's rows have it.
- Notification's comes from tools/notification_captures/chrome159_blocked.txt
  in the same way, its window's rows and its dedicated worker's. Its on<type>
  attributes are made as event handlers, because its objects exist here; an
  interface whose objects do not has its members refused whatever they are.

    gen_family_tables.py            write the table
    gen_family_tables.py --print    print it, writing nothing (the test's way)
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GPU_CAPTURE = ROOT / 'tools/gpu_captures/chrome159_m2a2.txt'
TT_CAPTURE = ROOT / 'tools/tt_captures/chrome159_tt.txt'
NOTE_CAPTURE = ROOT / 'tools/notification_captures/chrome159_blocked.txt'
OUT = ROOT / 'userland/libdom/family_tables.inc'

# Each family's interfaces and the capture they are read from. A family is
# made whole on the first touch of any of its names, so a name joins the
# family whose objects it is made with.
FAMILIES = {
    'D_FAMILY_WEBGL': ('gpu', [
        'WebGLObject', 'WebGLBuffer', 'WebGLFramebuffer', 'WebGLProgram', 'WebGLQuery',
        'WebGLRenderbuffer', 'WebGLSampler', 'WebGLShader', 'WebGLSync', 'WebGLTexture',
        'WebGLTransformFeedback', 'WebGLVertexArrayObject', 'WebGLContextEvent',
    ]),
    'D_FAMILY_TRUSTED_TYPES': ('tt', [
        'TrustedHTML', 'TrustedScript', 'TrustedScriptURL', 'TrustedTypePolicy',
        'TrustedTypePolicyFactory', 'TrustedHTMLParserOptions', 'SecurityPolicyViolationEvent',
    ]),
    'D_FAMILY_WEBGPU': ('gpu', [
        'GPU', 'GPUAdapter', 'GPUAdapterInfo', 'GPUBindGroup', 'GPUBindGroupLayout', 'GPUBuffer',
        'GPUBufferUsage', 'GPUCanvasContext', 'GPUColorWrite', 'GPUCommandBuffer',
        'GPUCommandEncoder', 'GPUCompilationInfo', 'GPUCompilationMessage',
        'GPUComputePassEncoder', 'GPUComputePipeline', 'GPUDevice', 'GPUDeviceLostInfo',
        'GPUError', 'GPUExternalTexture', 'GPUInternalError', 'GPUMapMode',
        'GPUOutOfMemoryError', 'GPUPipelineError', 'GPUPipelineLayout', 'GPUQuerySet',
        'GPUQueue', 'GPURenderBundle', 'GPURenderBundleEncoder', 'GPURenderPassEncoder',
        'GPURenderPipeline', 'GPUSampler', 'GPUShaderModule', 'GPUShaderStage',
        'GPUSupportedFeatures', 'GPUSupportedLimits', 'GPUTexture', 'GPUTextureUsage',
        'GPUTextureView', 'GPUUncapturedErrorEvent', 'GPUValidationError', 'WGSLLanguageFeatures',
    ]),
    'D_FAMILY_NOTIFICATION': ('note', ['Notification']),
}
# The interfaces that construct (see above).
CONSTRUCTS = {'WebGLContextEvent', 'SecurityPolicyViolationEvent', 'GPUValidationError',
              'GPUOutOfMemoryError', 'GPUInternalError', 'GPUPipelineError',
              'GPUUncapturedErrorEvent', 'Notification'}
# The interfaces whose on<type> attributes are event handlers here (see above).
HANDLERS = {'Notification'}
# Parents that are no family's: interfaces every realm has from its install.
OUTSIDE = {'Event', 'EventTarget', 'DOMException'}


def gpu_rows(realm='top'):
    """(section, name) -> [(key, value)] for one realm, the top window's by
    default."""
    table = {}
    for line in GPU_CAPTURE.read_text().splitlines():
        parts = line.split('|', 4)
        if len(parts) == 5 and parts[0] == realm:
            table.setdefault((parts[1], parts[2]), []).append((parts[3], parts[4]))
    return table


def tt_rows(realm):
    """The same shape, from the Trusted Types capture's shape section:
    a `proto X` key is the prototype's member X, any other the constructor's."""
    table = {}
    for line in TT_CAPTURE.read_text().splitlines():
        parts = line.split('|', 5)
        if len(parts) != 6 or parts[0] != 'none' or parts[1] != realm or parts[2] != 'shape':
            continue
        name, key, value = parts[3], parts[4], parts[5]
        if key.startswith('proto '):
            table.setdefault(('proto', name), []).append((key[len('proto '):], value))
        else:
            table.setdefault(('ctor', name), []).append((key, value))
    return table


def note_rows(realm):
    """The same shape, from the one interface's own capture, whose rows are
    `realm|question|answer`: those that say a shape are asked as `ctor X`,
    `static X` and `proto X`."""
    table = {}
    for line in NOTE_CAPTURE.read_text().splitlines():
        parts = line.split('|', 2)
        m = re.fullmatch(r'(ctor|static|proto) (\S+)', parts[1]) if len(parts) == 3 and parts[0] == realm else None
        if m:
            table.setdefault((m.group(1), 'Notification'), []).append((m.group(2), parts[2]))
    return table


def namespace(table, name):
    """The members of a name whose value is an object of constants, or None.
    Its row says the object's own enumerable members as JSON; that each is a
    constant, and its toStringTag and prototype, is
    tools/gpu_captures/chrome159_webgpu.txt's, which the DOM host compares."""
    own = dict(table.get(('global', name), [])).get('own', '')
    m = re.fullmatch(r'data w=y e=n c=y \[object ([A-Za-z0-9]+)\] (\{.*\})', own)
    if not m or m.group(1) != name:
        return None
    return [(key, 'D_FAMILY_STATIC_CONSTANT', 0, str(value)) for key, value in json.loads(m.group(2)).items()]


def interface(table, name, where):
    constants = namespace(table, name)
    if constants is not None:
        return {'name': name, 'parent': None, 'length': 0, 'members': constants, 'namespace': True}
    ctor = dict(table.get(('ctor', name), []))
    if 'name-length' not in ctor or 'parent' not in ctor:
        sys.exit('gen_family_tables: the ' + where + ' capture has no constructor rows for ' + name)
    m = re.fullmatch(r'name="([A-Za-z0-9]+)" length=(\d+)', ctor['name-length'])
    if not m or m.group(1) != name:
        sys.exit('gen_family_tables: ' + name + "'s name-length row: " + ctor['name-length'])
    length = int(m.group(2))
    p = re.fullmatch(r'function name="([A-Za-z0-9]+)" length=\d+', ctor['parent'])
    parent = p.group(1) if p else None
    if parent is None and ctor['parent'] != 'Function.prototype':
        sys.exit('gen_family_tables: ' + name + "'s parent row: " + ctor['parent'])
    proto = table.get(('proto', name), [])
    pparent = dict(proto).get('(parent)')
    if pparent != (parent + '.prototype' if parent else 'Object.prototype') and pparent != parent:
        sys.exit('gen_family_tables: ' + name + "'s prototype's parent is " + str(pparent))
    members = []
    for key, value in proto:
        if key in ('(parent)', '@@toStringTag', 'constructor'):
            continue
        members.append(member(name, key, value))
    for key, value in table.get(('static', name), []):
        members.append(member(name, key, value, static=True))
    # @@iterator is a second name of the operation it says, so it comes after.
    members.sort(key=lambda m: m[1] == 'D_FAMILY_ITERATOR')
    return {'name': name, 'parent': parent, 'length': length, 'members': members, 'namespace': False}


# A member is one of the shapes WebIDL gives a prototype or an interface
# object, each with the descriptor WebIDL gives it, so a row needs no flags:
# an attribute's accessors and an operation are enumerable and configurable
# (an operation writable too), a constant is enumerable and neither writable
# nor configurable, and @@iterator is the operation its function names,
# writable and configurable. Anything else in a capture stops the generator.
def member(owner, key, value, static=False):
    m = re.fullmatch(r'data w=y e=n c=y fn name="([A-Za-z0-9_]+)" length=0', value)
    if m and key == '@@iterator' and not static:
        return (m.group(1), 'D_FAMILY_ITERATOR', 0, None)
    m = re.fullmatch(r'accessor get="get ([A-Za-z0-9_]+)" set=(n|"set [A-Za-z0-9_]+") e=y c=y', value)
    if m and m.group(1) == key and static and m.group(2) == 'n':
        return (key, 'D_FAMILY_STATIC_GETTER', 0, None)
    if m and m.group(1) == key and not static:
        kind = ('D_FAMILY_GETTER' if m.group(2) == 'n' else
                'D_FAMILY_HANDLER' if owner in HANDLERS and key.startswith('on') else 'D_FAMILY_GETSET')
        return (key, kind, 0, None)
    m = re.fullmatch(r'data w=y e=y c=y fn name="([A-Za-z0-9_]+)" length=(\d+)', value)
    if m and m.group(1) == key:
        return (key, 'D_FAMILY_STATIC_METHOD' if static else 'D_FAMILY_METHOD', int(m.group(2)), None)
    m = re.fullmatch(r'data w=n e=y c=n number (-?[0-9.e+]+)', value)
    if m:
        return (key, 'D_FAMILY_STATIC_CONSTANT' if static else 'D_FAMILY_CONSTANT', 0, m.group(1))
    sys.exit('gen_family_tables: ' + owner + '.' + key + ' is a member this table cannot say: ' + value)


def generate():
    gpu = gpu_rows()
    # A source with a worker's own rows: its window's, its worker's, its name.
    realms = {'tt': (tt_rows('window'), tt_rows('worker'), 'Trusted Types'),
              'note': (note_rows('window'), note_rows('worker'), 'Notification')}
    made = {}
    order = []
    for family, (source, names) in FAMILIES.items():
        for name in names:
            if source == 'gpu':
                row = interface(gpu, name, 'gpu')
                row['workers'] = True
                row['members'] = [m + (True,) for m in row['members']]
            else:
                in_window, in_worker, called = realms[source]
                row = interface(in_window, name, called + ' window')
                worker = (interface(in_worker, name, called + ' worker')
                          if ('ctor', name) in in_worker else None)
                row['workers'] = worker is not None
                if worker is not None and (worker['parent'], worker['length']) != (row['parent'], row['length']):
                    sys.exit('gen_family_tables: ' + name + ' is another interface in a worker')
                theirs = {m[0]: m for m in worker['members']} if worker else {}
                for key in theirs:
                    if key not in {m[0] for m in row['members']}:
                        sys.exit('gen_family_tables: ' + name + '.' + key + ' is a worker\'s alone')
                for m in row['members']:
                    if m[0] in theirs and theirs[m[0]] != m:
                        sys.exit('gen_family_tables: ' + name + '.' + m[0] + ' differs in a worker')
                row['members'] = [m + (m[0] in theirs,) for m in row['members']]
            made[name] = (family, row)
    # Each interface after its parent, so a family is made in one pass.
    def place(name):
        if name in order:
            return
        parent = made[name][1]['parent']
        if parent and parent not in OUTSIDE:
            if parent not in made or made[parent][0] != made[name][0]:
                sys.exit('gen_family_tables: ' + name + "'s parent " + parent + ' is not in its family')
            place(parent)
        order.append(name)
    for _, names in FAMILIES.values():
        for name in names:
            place(name)
    out = ['/* Generated by tools/gen_family_tables.py from tools/gpu_captures/chrome159_m2a2.txt,',
           ' * tools/tt_captures/chrome159_tt.txt and',
           ' * tools/notification_captures/chrome159_blocked.txt: do not edit. The families\'',
           ' * interfaces, each after its parent, and their members in the capture\'s order',
           ' * (families.c reads it). */',
           'static const DFamilyMember kFamilyMembers[] = {']
    first = {}
    count = 0
    for name in order:
        first[name] = count
        for key, kind, length, value, workers in made[name][1]['members']:
            out.append('    {"%s", %s, %d, %s, %s},' % (key, kind, length, value or '0',
                                                       'true' if workers else 'false'))
            count += 1
    out.append('};')
    out.append('static const DFamilyInterface kFamilyInterfaces[] = {')
    for name in order:
        family, row = made[name]
        parent = '"%s"' % row['parent'] if row['parent'] else 'NULL'
        out.append('    {"%s", %s, %d, %s, %s, %s, %s, %d, %d},' % (
            name, parent, row['length'], 'true' if name in CONSTRUCTS else 'false',
            'true' if row['namespace'] else 'false', family,
            'true' if row['workers'] else 'false', first[name], len(row['members'])))
    out.append('};')
    return '\n'.join(out) + '\n'


if __name__ == '__main__':
    text = generate()
    if len(sys.argv) > 1 and sys.argv[1] == '--print':
        sys.stdout.write(text)
    else:
        OUT.write_text(text)
