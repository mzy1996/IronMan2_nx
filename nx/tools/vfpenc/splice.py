import io
base = r"J:\6209e33a1e2f044f985e059d72c07f8d\IronMan2_nx"
p = base + r"\nx\src\cpu\cpu_arm.c"
src = io.open(p, encoding='utf-8').read().split('\n')
new = io.open(base + r"\nx\tools\vfpenc\media_new.c", encoding='utf-8').read().rstrip('\n').split('\n')
start = next(i for i, l in enumerate(src) if l.startswith('// ------------------------------------------------------------------ media (011 space)'))
end = next(i for i, l in enumerate(src) if l.startswith('// ------------------------------------------------------------------ coprocessor'))
out = src[:start] + new + [''] + src[end:]
io.open(p, 'w', encoding='utf-8', newline='\n').write('\n'.join(out))
print("spliced", start, end, "->", len(out))
