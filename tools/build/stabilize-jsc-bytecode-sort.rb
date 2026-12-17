# Portability shim for the unmodified WebKit 2.54.0 Ruby bytecode generator.
#
# The upstream Section#sort! comparator returns 0 for opcode groups with the
# same priority. Ruby's Array#sort does NOT promise stable ordering: Windows
# RubyInstaller and Linux Ruby may assign different opcode IDs to equal keys.
# Preserve the original comparison *exactly*; only ties are resolved using
# their original source index. This shim affects just Section#sort!, never
# other Ruby operations or the upstream WebKit source tree.
require File.expand_path('../../third_party/wpewebkit/Source/JavaScriptCore/generator/Section.rb', __dir__)

class Section
  def sort!
    @opcodes = @opcodes.each_with_index.sort do |(a, ai), (b, bi)|
      if a.checkpoints || b.checkpoints
        raise "Bytecodes with checkpoints should have metadata: #{a.name}" if a.checkpoints && a.metadata.empty?
        raise "Bytecodes with checkpoints should have metadata: #{b.name}" if b.checkpoints && b.metadata.empty?
        result = a.checkpoints ? (b.checkpoints ? 0 : -1) : 1
      elsif a.name.downcase.include?('simd') || b.name.downcase.include?('simd')
        result = a.name.include?('simd') ? (b.name.include?('simd') ? 0 : 1) : -1
      else
        result = a.metadata.empty? ? (b.metadata.empty? ? 0 : 1) : -1
      end
      result == 0 ? ai <=> bi : result
    end.map(&:first)
  end
end
