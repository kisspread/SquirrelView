"""Remove old generated UE material nodes using a stable snapshot."""
import unreal as u


def clear(mat):
    graph = u.MaterialEditingLibrary
    before = graph.get_num_material_expressions(mat)
    if not before:
        return
    # In this engine version DeleteAllMaterialExpressions loops over the same
    # array that RemoveExpression compacts. It can leave disconnected nodes,
    # notably old VertexInterpolator and SubsurfaceMedium outputs, in the graph.
    owned = list(graph.get_material_expressions(mat))
    # Remove outputs before their input subgraphs to avoid dangling references.
    owned.sort(key=lambda item: not item.get_class().get_name().endswith(('Output','VertexInterpolator')))
    for item in owned:
        graph.delete_material_expression(mat, item)
    after = graph.get_num_material_expressions(mat)
    if after:
        raise RuntimeError(f'{mat.get_name()} retained {after} of {before} expressions')
    u.log(f'SQUIRREL_CLEARED {mat.get_name()} {before} -> {after}')
